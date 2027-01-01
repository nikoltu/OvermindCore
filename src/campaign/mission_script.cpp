#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/script_sounds.hpp"
#include "omc/campaign/conversation_data.hpp"
#include "omc/campaign/unit_filter.hpp"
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
#include <tuple>

#include "omc/rules/map_world.hpp"
#include "omc/rules/script_writes.hpp"
#include "omc/casc/storage.hpp"
#include "omc/data/catalog.hpp"
#include "omc/core/xml.hpp"
#include "omc/formats/map_info.hpp"
#include "omc/formats/document_header.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/script/script_math.hpp"
#include "omc/sim/script_access.hpp"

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

std::int64_t seconds_ticks(double seconds) {
    return seconds <= 0 ? std::int64_t(0) : script::whole_number(std::ceil(seconds * script::Vm::kTicksPerSecond));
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
    out.map = map_prefix;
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
        const formats::MapInfoHeader info = formats::parse_map_info(store.read_by_name(map_root + "/MapInfo"));
        out.player_control = info.player_control;
        out.player_start = info.player_start;
        out.player_race = info.player_race;
        out.player_color = info.player_color;
        out.playable = {double(info.playable_x0), double(info.playable_y0), double(info.playable_x1), double(info.playable_y1)};
        out.room = true;
        store.read_by_name(map_root + "/t3HeightMap");
        out.room = false;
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
    out.talk_defs = std::make_shared<ConversationDefs>();
    out.textures = std::make_shared<TextureDefs>();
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
        try {
            out.talk_defs->add_catalog_xml(store.read_by_name(data + "/GameData/ConversationData.xml"));
        } catch (const std::exception&) {
        }
        try {
            out.textures->add_catalog_xml(store.read_by_name(data + "/GameData/TextureData.xml"));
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
    natives_.mission = ld.map;
    set_conversations(ld.conversations);
    talk_defs_ = ld.talk_defs;
    textures_ = ld.textures;
    map_from_install_ = ld.from_install;
    player_control_ = ld.player_control;
    player_start_ = ld.player_start;
    player_race_ = ld.player_race;
    map_color_ = ld.player_color;
    playable_ = ld.playable;
    room_.whole_map = ld.room;
    const char* old = std::getenv("OMC_SOUND_LENGTH_OLD");
    sounds_ = ld.sounds;
    if (ld.sounds && !(old && *old && *old != '0')) {
        std::shared_ptr<SoundLengths> s = ld.sounds;
        set_sound_length([s](const std::string& sound, int index) { return s->seconds(sound, index); });
    }
    attach_sounds(ld.sounds);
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
            placed_absent_[pu.id] = pu.absent;
            continue;
        }
        if (wid >= world_.units().size()) break;
        placed_to_world_[pu.id] = wid;
        types_[wid] = pu.unit_type;
        record_rebuild(pu, wid);
        if (pu.hidden) hidden_.insert(unit_handle(wid));
        if (!pu.look.empty() || !pu.decal.empty()) room_.placed_looks[unit_handle(wid)] = {pu.look, pu.decal};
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
        if (!env_flag("OMC_POINT_FACING_OLD")) po.facing = po.facing < 90.0 ? po.facing + 270.0 : po.facing - 90.0;
        points_[p.id] = po;
        if (p.no_fly > 0) no_fly_.push_back({sim::Fixed::from_double(p.x), sim::Fixed::from_double(p.y), sim::Fixed::from_double(p.no_fly)});
    }
    for (formats::MapRegion& r : regions) regions_[r.id] = std::move(r);
    if (!env_flag("OMC_SCRIPT_UNIT_EVENTS_OLD")) world_.set_event_tap(true);
    run_report_ = RunReport::open(world_);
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
    rt_.set_object_roots([this](std::vector<std::int64_t>& ids) {
        ids.insert(ids.end(), {last_created_group_, last_cargo_group_, last_bank_, last_actor_});
        keep_hunted_groups(ids);
        for (const auto& known : {&ground_.region_objects, &ground_.point_objects})
            for (const auto& entry : *known) ids.push_back(entry.second);
    });
    bind();
}

std::int64_t MissionScript::handle_for_placed(int placed_id) const {
    auto it = placed_to_world_.find(placed_id);
    return it == placed_to_world_.end() ? 0 : unit_handle(it->second);
}

bool MissionScript::lofted_type_old() {
    static const bool old = env_flag("OMC_SCRIPT_LOFTED_TYPE_OLD");
    return old;
}

const std::string& MissionScript::unit_type(std::int64_t handle) const {
    static const std::string kNone;
    static const bool old = env_flag("OMC_SCRIPT_UNIT_TYPE_OLD");
    if (handle <= 0) return kNone;
    const std::size_t k = std::size_t(handle - 1);
    static const bool form_old = env_flag("OMC_SCRIPT_UNIT_FORM_OLD");
    if (!form_old && !rt_.vm().first_run_version() && k < world_.units().size() && !world_.units()[k].catalog_id.empty()) {
        const sim::Unit& u = world_.units()[k];
        if (cat_ && u.flying && (u.attributes & sim::kAttrStructure) != 0 && !lofted_type_old())
            if (const data::Catalog::Entry* air = cat_->find("CUnit", cat_->liftoff_target(u.catalog_id))) return air->id;
        static const bool burrowed_old = env_flag("OMC_BURROWED_TYPE_OLD");
        if (cat_ && u.burrowed && !burrowed_old) return cat_->burrowed_form(u.catalog_id);
        return u.catalog_id;
    }
    if (k < types_.size() && !types_[k].empty()) return types_[k];
    if (old || rt_.vm().first_run_version() || k >= world_.units().size()) return kNone;
    return world_.units()[k].catalog_id;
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

std::vector<MissionScript::GroupLoop>& MissionScript::thread_loops(const script::Thread& t, bool players) {
    std::vector<GroupLoop>& v = (players ? player_loops_ : loops_)[t.id];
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

void MissionScript::report_unbound() {
    const std::vector<std::string>& names = rt_.vm().unbound_calls();
    for (; unbound_reported_ < names.size(); ++unbound_reported_) rt_.log(script::kUnboundLog, names[unbound_reported_]);
}

bool MissionScript::start() {
    const StepGuard guard(in_step_);
    convert_placed_burrowed();
    enable_placed_larvae();
    GuardPosts::settle(*this);
    start_room_noises(false);
    const bool ok = rt_.start("InitMap");
    scan_deaths();
    scan_regions();
    if (!natives_.targeting) scan_unit_targets();
    report_unbound();
    return ok;
}

void MissionScript::scan_deaths() {
    static const bool order_old = env_flag("OMC_SCRIPT_DEATH_ORDER_OLD");
    std::map<std::uint32_t, std::uint32_t> killers;
    static const bool effects_old = env_flag("OMC_SCRIPT_EFFECTS_OLD");
    std::map<std::uint32_t, std::int32_t> owners;
    static const bool by_number = env_flag("OMC_SCRIPT_DEATH_SEQUENCE_OLD");
    std::vector<std::size_t> dead;
    const std::vector<sim::World::TapDeath> deaths = world_.take_tap_deaths();
    if (run_report_) run_report_->died(deaths);
    for (const sim::World::TapDeath& d : deaths) {
        if (!by_number && !rt_.vm().first_run_version()) dead.push_back(d.victim);
        if (!order_old && !rt_.vm().first_run_version()) {
            if (d.killer < world_.units().size() && !sim::DamageTap::by_player_alone(world_, d.victim, d.killer, d.player)) killers[d.victim] = d.killer;
            else if (!effects_old && d.player >= 0) owners[d.victim] = d.player;
        }
    }
    const std::size_t n = world_.units().size();
    if (alive_.size() < n) alive_.resize(n, 0);
    if (types_.size() < n) types_.resize(n);
    const std::size_t known = dead.size();
    for (std::size_t k = 0; k < known + n; ++k) {
        const std::size_t i = k < known ? dead[k] : k - known;
        if (i >= n) continue;
        const bool now_alive = world_.units()[i].alive;
        if (alive_[i] && !now_alive) {
            ++deaths_seen_;
            script::EventContext ev;
            ev.unit = unit_handle(std::uint32_t(i));
            ev.player = script_player(world_.units()[i].player);
            if (const auto k = killers.find(std::uint32_t(i)); k != killers.end()) {
                ev.other_unit = unit_handle(k->second);
                ev.source_player = script_player(world_.units()[k->second].player);
            } else if (const auto o = owners.find(std::uint32_t(i)); o != owners.end()) {
                ev.source_player = script_player(o->second);
            }
            rt_.log("unit_died", types_[i] + "#" + std::to_string(i + 1));
            const std::int64_t h = ev.unit;
            rt_.fire("UnitDied",
                     [this, h](const script::EventReg& r) {
                         if (r.args.size() < 2 || r.args[1].i == 0) return true;
                         return rt_.resolve_unitref(r.args[1].i) == h;
                     },
                     ev);
            note_rebuild_death(h);
        }
        alive_[i] = now_alive ? 1 : 0;
    }
}

void MissionScript::scan_regions() {
    static const bool old = [] {
        const char* e = std::getenv("OMC_REGION_EVENTS_OLD");
        return e && *e && *e != '0';
    }();
    static const bool null_old = env_flag("OMC_REGION_NULL_UNIT_OLD");
    static const bool cargo_old = env_flag("OMC_SCRIPT_TRANSPORT_EVENT_OLD");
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
        const bool track_all = !null_old && !rt_.vm().first_run_version();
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
        if (baseline && is_range && want_enter) order_refusals_.note_far_center(world_.nav(), *unit(center_unit), range);
        if (st.size() < n) st.resize(n, std::int8_t(baseline ? -1 : 0));
        for (std::size_t u = 0; u < n; ++u) {
            const sim::Unit& su = world_.units()[u];
            const std::int64_t h = unit_handle(std::uint32_t(u));
            bool inside = false;
            if (su.alive && !su.hidden && (cargo_old || !su.loaded) && h != center_unit && (track_all || !filter || filter == h)) {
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
            if (track_all && r.args[1].i && filter != h) continue;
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
    const std::vector<sim::TapDamage> damages = sim::DamageTap::take(world_);
    if (run_report_) run_report_->hit(damages);
    const bool by_damage = damage_events();
    const std::size_t n = world_.units().size();
    for (const sim::World::TapOrder& t : orders) {
        if (t.id >= n) continue;
        const sim::Unit& su = world_.units()[t.id];
        std::string abil;
        int cmd = 0;
        switch (t.order.type) {
            case sim::OrderType::Move: abil = "move"; cmd = t.order.phase == sim::kTurnInPlace ? 4 : 0; break;
            case sim::OrderType::Patrol: abil = "move"; cmd = 1; break;
            case sim::OrderType::HoldPosition: abil = "move"; cmd = 2; break;
            case sim::OrderType::Attack:
            case sim::OrderType::AttackMove: abil = "attack"; break;
            default: abil = order_ability(su, t.order); break;
        }
        const std::int64_t h = unit_handle(t.id);
        auto o = std::make_unique<OrderObj>();
        o->ability = abil;
        const std::string name = abil;
        for (char& ch : abil) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        const bool unload = t.order.type == sim::OrderType::Unload;
        const std::uint32_t aim = unload && t.order.target == t.id ? sim::kNoTarget : t.order.target;
        if (unload && !abil.empty()) cmd = unload_command_old() || rt_.vm().first_run_version() ? 1 : unload_command(su, t.order);
        o->cmd = cmd;
        o->kind = aim != sim::kNoTarget ? 2 : 1;
        o->x = t.order.tx.to_double();
        o->y = t.order.ty.to_double();
        o->target = aim != sim::kNoTarget ? unit_handle(aim) : 0;
        script::EventContext ev;
        ev.unit = h;
        ev.player = script_player(su.player);
        ev.target = o->target;
        ev.order = rt_.vm().add_object(std::move(o));
        if (!abil.empty() && t.order.type != sim::OrderType::Cast) {
            const std::int64_t at = aim != sim::kNoTarget ? unit_handle(aim) : 0;
            fire_ability_event(h, name, cmd, -2, at);
            fire_ability_event(h, name, cmd, -3, at);
        }
        unit_event_fires_["UnitOrder"] += rt_.fire(
            "UnitOrder",
            [this, h, unload, &abil, cmd](const script::EventReg& r) {
                if (r.args.size() > 1 && r.args[1].i != 0 && rt_.resolve_unitref(r.args[1].i) != h) return false;
                if (r.args.size() < 3 || r.args[2].i == 0) return true;
                const script::AbilCmdObj* ac = rt_.vm().as<script::AbilCmdObj>(r.args[2].i);
                if (!ac) return true;
                std::string want = ac->ability;
                for (char& ch : want) ch = char(std::tolower(static_cast<unsigned char>(ch)));
                return !abil.empty() && want == abil && (ac->index == cmd || (unload && ac->index == 2));
            },
            ev);
    }
    const std::int64_t fatal_id = script_const("c_unitDamageFatal", -1);
    const std::int64_t nonfatal_id = script_const("c_unitDamageNonFatal", -1);
    static const bool fatal_old = env_flag("OMC_SCRIPT_FATAL_EACH_HIT_OLD");
    raise_casts_before_hits(damages);
    if (by_damage) raise_damages(damages);
    std::map<std::uint32_t, std::size_t> last_hit;
    if (!fatal_old && !rt_.vm().first_run_version())
        for (std::size_t k = 0; k < hits.size(); ++k) last_hit[hits[k].target] = k;
    for (std::size_t k = 0; k < hits.size(); ++k) {
        const sim::World::HitEvent& hv = hits[k];
        if (hv.target >= n || hv.attacker >= n) continue;
        const sim::Unit& tu = world_.units()[hv.target];
        const sim::Unit& au = world_.units()[hv.attacker];
        script_hit(hv.attacker, hv.target);
        if (!by_damage) note_town_hit(hv.attacker, hv.target);
        const std::int64_t th = unit_handle(hv.target), ah = unit_handle(hv.attacker);
        const bool fatal = !tu.alive && (last_hit.empty() || last_hit.at(hv.target) == k);
        script::EventContext ev;
        ev.unit = th;
        ev.player = script_player(tu.player);
        ev.other_unit = ah;
        ev.source_player = script_player(au.player);
        ev.amount = hv.amount.to_double();
        ev.target = th;
        if (!by_damage) unit_event_fires_["UnitDamaged"] += rt_.fire(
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

static bool handicap_birth_old() { return OMC_ENV_ONCE("OMC_HANDICAP_BIRTH_OLD") != nullptr; }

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
    static const bool kWritesOld = env_flag("OMC_HANDICAP_WRITES_OLD");
    const auto written = [&](const sim::Unit& u, const char* field, std::uint64_t& seen, bool same_owner, bool changed) {
        if (kWritesOld) return false;
        const std::uint64_t now = app::unit_write_key(world_, u, field);
        return now != std::exchange(seen, now) && now != 0 && (same_owner || changed);
    };
    for (std::size_t id = 0; id < n; ++id) {
        sim::Unit& u = world_.unit(std::uint32_t(id));
        if (!u.alive) continue;
        HandicapSeen& s = handicap_seen_[id];
        const std::uint64_t levels = (std::uint64_t(u.upgrades_folded) << 32) + sim::RuleAccess::upgrade_level(world_, u.player);
        const bool by_type = handicap_birth_old();
        if (!by_type && u.whole_life.raw() != 0) std::tie(s.base_hp, s.set_hp) = std::tie(u.whole_life, u.lowered_life);
        if (!by_type && u.whole_shields.raw() != 0) std::tie(s.base_sh, s.set_sh) = std::tie(u.whole_shields, u.lowered_shields);
        if (by_type ? !s.init || s.type_id != u.type_id : !s.init || u.whole_life.raw() == 0) {
            s.init = true;
            s.type_id = u.type_id;
            s.base_hp = u.hp_max;
            s.base_sh = u.shields_max;
            s.write_hp = app::unit_write_key(world_, u, "LifeMax");
            s.write_sh = app::unit_write_key(world_, u, "ShieldsMax");
        } else {
            if (!by_type && std::exchange(s.type_id, u.type_id) != u.type_id) {
                s.write_hp = app::unit_write_key(world_, u, "LifeMax");
                s.write_sh = app::unit_write_key(world_, u, "ShieldsMax");
            }
            const bool same_owner = s.player == u.player, same_writes = same_owner && s.levels == levels;
            s.base_hp = !same_writes && written(u, "LifeMax", s.write_hp, same_owner, u.hp_max != s.set_hp) ? u.hp_max : s.base_hp + (u.hp_max - s.set_hp);
            if (!by_type && u.whole_shields.raw() == 0) s.base_sh = s.set_sh = u.shields_max;
            s.base_sh = !same_writes && written(u, "ShieldsMax", s.write_sh, same_owner, u.shields_max != s.set_sh) ? u.shields_max
                                                                                                     : s.base_sh + (u.shields_max - s.set_sh);
        }
        s.player = u.player;
        s.levels = levels;
        const auto it = handicap_.find(u.player);
        const int pct = it == handicap_.end() ? 100 : it->second;
        const sim::Fixed hp_to = scaled(s.base_hp, pct), sh_to = scaled(s.base_sh, pct);
        if (u.hp_max != hp_to) {
            if (u.constructing && !handicap_birth_old()) {
                u.build_hp_acc = rescale(u.build_hp_acc, hp_to, u.hp_max);
                u.build_hp0 = rescale(u.build_hp0, hp_to, u.hp_max);
            }
            u.hp = rescale(u.hp, hp_to, u.hp_max);
            u.hp_max = hp_to;
        }
        if (u.shields_max != sh_to) {
            if (u.constructing && !handicap_birth_old()) {
                u.build_sh_acc = rescale(u.build_sh_acc, sh_to, u.shields_max);
                u.build_sh0 = rescale(u.build_sh0, sh_to, u.shields_max);
            }
            u.shields = rescale(u.shields, sh_to, u.shields_max);
            u.shields_max = sh_to;
        }
        if (u.hp > u.hp_max) u.hp = u.hp_max;
        if (u.shields > u.shields_max) u.shields = u.shields_max;
        s.set_hp = u.hp_max;
        s.set_sh = u.shields_max;
        if (by_type) continue;
        u.whole_life = s.base_hp;
        u.lowered_life = s.set_hp;
        u.whole_shields = s.base_sh;
        u.lowered_shields = s.set_sh;
    }
}

static bool cargo_spot_old() {
    static const bool old = env_flag("OMC_SCRIPT_CARGO_SPOT_OLD");
    return old;
}

void MissionScript::step_to(std::int64_t tick) {
    static const bool order_old = env_flag("OMC_SCRIPT_DEATH_ORDER_OLD");
    const StepGuard guard(in_step_);
    for (std::int64_t k = rt_.vm().now() + 1; k <= tick; ++k) {
        rt_.vm().set_now(k - 1);
        const bool deaths_first = order_old || rt_.vm().first_run_version();
        if (!deaths_first) scan_unit_events();
        scan_deaths();
        move_attached_regions();
        scan_regions();
        if (deaths_first) scan_unit_events();
        if (!deaths_first && !cargo_spot_old()) sim::ScriptAccess::carry_along(world_);
        scan_cargo();
        scan_autocast();
        scan_pickups();
        scan_properties();
        scan_handicap();
        scan_script_events();
        step_rebuild();
        step_waves();
        step_own_units();
        step_town();
        step_harvest();
        expire_reveals();
        step_idle_waits();
        step_hub_view();
        room_.step(rt_.vm().now());
        step_held_click();
        step_talk(k);
        step_sounds(k);
        step_dialogs();
        developer_calls(k);
        rt_.step_to(k);
        end_escort_waves();
        step_ending(k);
        if (!natives_.targeting) scan_unit_targets();
        if (run_report_) run_report_->step(*this);
    }
    scan_deaths();
    rt_.vm().run_ready();
    pings_.step(world_, rt_.vm().now());
    report_unbound();
}

void MissionScript::bind_units() {
    script::Vm& vm = rt_.vm();
    vm.bind("UnitFromId", [this](NativeCall& c) {
        const std::int64_t h = handle_for_placed(int(c.i(0)));
        if (h) return Value::of_handle(h);
        if (const auto left = placed_absent_.find(int(c.i(0))); left != placed_absent_.end())
            rt_.log("placed_unit_left_out", std::to_string(c.i(0)) + (left->second ? " not at this difficulty" : " marked as not created"));
        else
            rt_.vm().note_error("UnitFromId: unknown placed unit " + std::to_string(c.i(0)));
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
        static const bool plain = env_flag("OMC_SCRIPT_CREATE_FACING_OLD");
        const double turned = std::fmod(u->facing.to_double() * 180.0 / kPi + 360.0, 360.0);
        return Value::of_handle(rt_.make_point(u->x.to_double(), u->y.to_double(), plain ? 0.0 : turned));
    });
    vm.bind("UnitSetOwner", [this](NativeCall& c) {
        static const bool old = env_flag("OMC_SCRIPT_OWNER_OLD");
        if (sim::Unit* u = unit(c.i(0))) {
            const std::int32_t to = world_player(int(c.i(1)));
            if (rt_.vm().first_run_version()) {
                u->player = to;
                return Value{};
            }
            if (!old)
                for (sim::BehaviorInstance& b : u->behaviors)
                    if (b.innate && b.fx_origin == u->player) b.fx_origin = to;
            sim::ScriptAccess::change_owner(world_, *u, to, true);
            if (!handicap_birth_old()) scan_handicap();
        }
        return Value{};
    });
    vm.bind("UnitSetPosition", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1));
        if (u && p) {
            static const bool old = env_flag("OMC_SCRIPT_POSITION_OLD");
            const sim::Fixed x = sim::Fixed::from_double(p->x), y = sim::Fixed::from_double(p->y);
            if (!old && !rt_.vm().first_run_version() && world_.teleport_unit(u->id, x, y)) return Value{};
            u->x = x;
            u->y = y;
        }
        return Value{};
    });
    auto kill = [this](NativeCall& c) {
        if (sim::Unit* u = unit(c.i(0))) u->alive = false;
        return Value{};
    };
    vm.bind("UnitKill", [this, kill](NativeCall& c) {
        if (const sim::Unit* u = unit(c.i(0)); u && u->alive) sim::ScriptAccess::note_death(world_, *u);
        kill(c);
        if (unit(c.i(0))) sim::DeadFootprints::lay(world_, std::uint32_t(c.i(0) - 1));
        return Value{};
    });
    vm.bind("UnitRemove", [this, kill](NativeCall& c) {
        static const bool old = env_flag("OMC_SCRIPT_REMOVE_DIES_OLD");
        const sim::Unit* u = unit(c.i(0));
        const std::size_t k = u && u->alive ? std::size_t(c.i(0) - 1) : alive_.size();
        if (!old && !rt_.vm().first_run_version() && k < alive_.size()) alive_[k] = 0;
        if (sim::Unit* gone = unit(c.i(0)); gone && gone->alive) {
            gone->dead_print_done = true;
            gone->cargo_death = false;
        }
        return kill(c);
    });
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
}

void MissionScript::bind_placed_regions() {
    script::Vm& vm = rt_.vm();
    static const bool copies = env_flag("OMC_SCRIPT_PLACED_COPIES_OLD");
    vm.bind("RegionFromId", [this](NativeCall& c) {
        const auto known = ground_.region_objects.find(int(c.i(0)));
        if (known != ground_.region_objects.end()) return Value::of_handle(known->second);
        auto it = regions_.find(int(c.i(0)));
        if (it == regions_.end()) {
            rt_.vm().note_error("RegionFromId: unknown region " + std::to_string(c.i(0)));
            return Value{};
        }
        auto r = std::make_unique<RegionObj>();
        r->region = it->second;
        const std::int64_t handle = rt_.vm().add_object(std::move(r));
        if (!copies) ground_.region_objects[it->first] = handle;
        return Value::of_handle(handle);
    });
    vm.bind("PointFromId", [this](NativeCall& c) {
        const auto known = ground_.point_objects.find(int(c.i(0)));
        if (known != ground_.point_objects.end()) return Value::of_handle(known->second);
        const auto it = points_.find(int(c.i(0)));
        if (it == points_.end()) {
            rt_.vm().note_error("PointFromId: unknown point " + std::to_string(c.i(0)));
            return Value{};
        }
        const std::int64_t handle = rt_.make_point(it->second.x, it->second.y, it->second.facing, it->second.height);
        if (!copies) ground_.point_objects[it->first] = handle;
        return Value::of_handle(handle);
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
}

void MissionScript::bind_unit_queries() {
    script::Vm& vm = rt_.vm();
    vm.bind("UnitFilter", [this](NativeCall& c) {
        auto f = std::make_unique<UnitFilterObj>();
        f->req[0] = std::uint32_t(c.i(0));
        f->req[1] = std::uint32_t(c.i(1));
        f->exc[0] = std::uint32_t(c.i(2));
        f->exc[1] = std::uint32_t(c.i(3));
        return Value::of_handle(rt_.vm().add_object(std::move(f)));
    });

    static const bool filter_old = env_flag("OMC_SCRIPT_FILTER_OLD");
    static const bool hangar_old = env_flag("OMC_SCRIPT_HANGAR_COUNT_OLD");
    auto query = [this](const std::string& type, int player, std::int64_t region, int max_count,
                                const std::vector<std::int64_t>* within, std::int64_t filter = 0) {
        const RegionObj* r = rt_.vm().as<RegionObj>(region);
        const UnitFilterObj* uf = filter_old ? nullptr : rt_.vm().as<UnitFilterObj>(filter);
        std::vector<std::int64_t> out;
        auto consider = [&](std::uint32_t i) {
            const sim::Unit& u = world_.units()[i];
            if (!u.alive || (!within && !hangar_old && u.loaded && u.transport_id == sim::kNoTarget)) return;
            if (!type.empty() && unit_type(unit_handle(i)) != type) return;
            if (player != kPlayerAny && script_player(u.player) != player) return;
            if (!passes_filter(u, uf, cat_)) return;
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
        vm.bind("UnitFilterMatch", [this](NativeCall& c) {
            sim::Unit* u = unit(c.i(0));
            if (!u) return Value::of_bool(false);
            return Value::of_bool(passes_filter(*u, rt_.vm().as<UnitFilterObj>(c.i(2)), cat_));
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
}

void MissionScript::bind_unit_groups() {
    script::Vm& vm = rt_.vm();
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
}

void MissionScript::bind_group_loops() {
    script::Vm& vm = rt_.vm();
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
}

void MissionScript::bind() {
    script::Vm& vm = rt_.vm();
    bind_units();
    bind_placed_regions();
    bind_unit_queries();
    bind_unit_groups();
    bind_group_loops();
    vm.bind("GameOver", [this](NativeCall& c) {
        if (ending_.called && game_over_player_ == int(c.i(0)) && !env_flag("OMC_GAME_OVER_TWICE_OLD")) {
            rt_.log("game_over", "the match is decided, type " + std::to_string(c.i(1)) + " comes too late");
            return Value{};
        }
        static const bool other_old = env_flag("OMC_GAME_OVER_PLAYER_OLD");
        if (ending_.called && game_over_player_ != int(c.i(0)) && !other_old && !rt_.vm().first_run_version()) {
            const bool own = int(c.i(0)) == 1;
            rt_.log("game_over", "p" + std::to_string(c.i(0)) + " type " + std::to_string(c.i(1)) + (own ? "" : " beside the first result"));
            if (!own) return Value{};
        }
        game_over_player_ = int(c.i(0));
        game_over_type_ = int(c.i(1));
        ending_.called = !native_switch("OMC_CAMPAIGN_ENDING_OLD");
        rt_.log("game_over", "p" + std::to_string(c.i(0)) + " type " + std::to_string(c.i(1)));
        return Value{};
    });
    vm.bind("PlayerDifficulty", [this](NativeCall&) { return Value::of_int(difficulty_); });
    bind_presentation();
    bind_banks();
    bind_data();
    bind_world();
    bind_cinematic();
    bind_music();
    bind_loops();
    bind_waits();
    bind_natives();
}

void MissionScript::bind_loops() {
    static const bool old = env_flag("OMC_SCRIPT_LOOPS_OLD");
    if (old) return;
    script::Vm& vm = rt_.vm();
    auto bind = [&vm](const char* name, script::NativeFn fn) { vm.bind_since(script::kRunVersion, name, std::move(fn)); };
    bind("PlayerGroupActive", [this](NativeCall&) {
        auto g = std::make_unique<script::PlayerGroupObj>();
        for (int p = 0; p < int(player_control_.size()); ++p)
            if (player_control_[std::size_t(p)] > 0) g->players.push_back(p);
        return Value::of_handle(rt_.vm().add_object(std::move(g)));
    });
    bind("PlayerGroupLoopBegin", [this](NativeCall& c) {
        GroupLoop l;
        if (const auto* g = rt_.vm().as<script::PlayerGroupObj>(c.i(0))) l.units.assign(g->players.begin(), g->players.end());
        l.depth = c.th.frames.size();
        if (l.depth) l.fn = c.th.frames.back().fn;
        thread_loops(c.th, true).push_back(std::move(l));
        return Value{};
    });
    bind("PlayerGroupLoopStep", [this](NativeCall& c) {
        auto& v = thread_loops(c.th, true);
        if (!v.empty()) ++v.back().at;
        return Value{};
    });
    bind("PlayerGroupLoopDone", [this](NativeCall& c) {
        auto& v = thread_loops(c.th, true);
        return Value::of_bool(v.empty() || v.back().at >= v.back().units.size());
    });
    bind("PlayerGroupLoopCurrent", [this](NativeCall& c) {
        auto& v = thread_loops(c.th, true);
        return Value::of_int(v.empty() || v.back().at >= v.back().units.size() ? -1 : v.back().units[v.back().at]);
    });
    bind("PlayerGroupLoopEnd", [this](NativeCall& c) {
        auto& v = thread_loops(c.th, true);
        if (!v.empty()) v.pop_back();
        if (v.empty()) player_loops_.erase(c.th.id);
        return Value{};
    });
    const std::vector<script::NativeInfo>& natives = vm.program().natives;
    for (std::size_t k = 0; k < natives.size(); ++k) {
        const std::string name = natives[k].name;
        if (name.size() < 8 || name.compare(name.size() - 8, 8, "LoopDone") != 0 || vm.bound(k)) continue;
        bind(name.c_str(), [this, name](NativeCall&) {
            note_unsupported(name);
            return Value::of_bool(true);
        });
    }
}

void MissionScript::bind_natives() {
    bind_ping_natives();
    bind_unit_natives();
    bind_view_natives();
    bind_text_natives();
    bind_ai_natives();
    bind_event_natives();
    bind_hub_view_natives();
    bind_look_natives();
    bind_ground_natives();
    bind_attach_native();
    bind_room_natives();
    bind_data_natives();
    bind_more_unit_natives();
    bind_more_player_natives();
    bind_sight_natives();
    bind_time_natives();
    bind_sound_mute();
    bind_small_natives();
    bind_screen_natives();
    bind_play_natives();
    bind_effect_natives();
    bind_damage_natives();
    bind_spawn_point_native();
}

double MissionScript::sound_seconds(std::int64_t soundlink) {
    const SoundLinkObj* l = rt_.vm().as<SoundLinkObj>(soundlink);
    return l ? link_seconds(l->sound, l->index) : 0.0;
}

double MissionScript::link_seconds(const std::string& sound, int index) {
    const double v = sound_length_ ? sound_length_(sound, index) : 0.0;
    if (v > 0) return v;
    if (!room_rules_ || !sound_source_ || native_switch("OMC_SOUND_LENGTH_OLD")) return 0.0;
    return double(sound_source_->length(sound, index)) / double(kSoundSecond);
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

std::string MissionScript::voice_file(const std::string& sound) const {
    const std::vector<std::string> files = sounds_ ? sounds_->files(sound) : std::vector<std::string>();
    return files.empty() ? std::string() : files.front();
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
            out.push_back({t.speaker, t.text, t.portrait, t.start_tick, t.sound, window_face(std::size_t(&t - transmissions_.data()))});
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
            if (o.destroyed || !objective_shown(std::int64_t(&o - objectives_.data()) + 1, 1) || o.state <= 0 || o.name.empty() || o.primary != (pass == 0)) continue;
            const char* mark = o.state == 2 ? "[x] " : o.state == 3 ? "[-] " : "[ ] ";
            out.push_back(std::string(mark) + (o.primary ? "" : "Bonus: ") + o.name);
        }
    for (std::string& line : board_lines(1)) out.push_back(std::move(line));
    return out;
}

void MissionScript::apply_camera_info(std::int64_t player, std::int64_t info, double seconds, double slow_part, bool to_target) {
    const CameraInfoObj* o = rt_.vm().as<CameraInfoObj>(info);
    rt_.log("camera", o ? o->camera.name : std::string("-"));
    if (o && player == 1) {
        const bool own = o->camera.target_x != 0.0f || o->camera.target_y != 0.0f;
        CameraStep s;
        s.aimed = to_target;
        s.x = own ? o->camera.target_x : o->camera.x;
        s.y = own ? o->camera.target_y : o->camera.y;
        s.whole = true;
        s.values = o->camera.values;
        s.seconds = seconds;
        s.slow_part = slow_part;
        step_camera(std::move(s));
    }
    if (o && player == 1 && !env_flag("OMC_SCRIPT_CAMERA_OLD")) {
        const bool aimed = o->camera.target_x != 0.0f || o->camera.target_y != 0.0f;
        if (to_target) {
            camera_.x = aimed ? o->camera.target_x : o->camera.x;
            camera_.y = aimed ? o->camera.target_y : o->camera.y;
        }
        camera_.values = o->camera.values;
        camera_.model_unit = 0;
        ++camera_.seq;
    }
    if (o && room_rules_) {
        hub_.looks.erase(int(player));
        const std::int64_t ticks = room_ticks(seconds);
        if (ticks > 0 && !native_switch("OMC_ROOM_CAMERA_TURN_OLD")) room_.use_camera(std::int32_t(player), 0, std::string(), rt_.vm().now(), ticks);
        else room_.cameras.erase(std::int32_t(player));
    }
}

void MissionScript::bind_transmissions() {
    script::Vm& vm = rt_.vm();
    vm.bind("SoundLink", [this](NativeCall& c) {
        auto l = std::make_unique<SoundLinkObj>();
        l->sound = c.s(0);
        l->index = int(c.i(1));
        if (sounds_) sounds_->prepare(l->sound, l->index);
        return Value::of_handle(rt_.vm().add_object(std::move(l)));
    });
    vm.bind("SoundLengthSync", [this](NativeCall& c) { return Value::of_fixed(sound_seconds(c.i(0))); });
    vm.bind("TransmissionSendForPlayer", [this](NativeCall& c) {
        double len = sound_seconds(c.i(5));
        const double film = film_source_seconds(c);
        if (film > 0.0 && len <= 0.0) len = film;
        const double d = c.f(8);
        double total = len;
        switch (c.i(9)) {
            case 1: total = len + d; break;
            case 2: total = len - d; break;
            case 3: total = d; break;
            default: break;
        }
        const std::int64_t n = seconds_ticks(total);
        const SoundLinkObj* l = rt_.vm().as<SoundLinkObj>(c.i(5));
        const std::int64_t tr_start = rt_.vm().now();
        Transmission tr;
        tr.start_tick = tr_start;
        tr.end_tick = tr.start_tick + n;
        tr.speaker = c.s(6);
        tr.text = transmission_line(l ? l->sound : std::string(), c.s(7), tr.speaker);
        if (l && !native_switch("OMC_LINE_SOUND_OLD")) tr.sound = l->sound;
        const bool no_portrait = (c.i(2) == kGamePortrait || c.i(2) == 0) && !speaker_portrait_old();
        if (!no_portrait) tr.portrait = speaker_from_args(c, 0, 5);
        if (!no_portrait && !tr.portrait.found() && l && sounds_) {
            const SpeakerRef who = conversation_speaker(sounds_->attr(l->sound, "Speaker"));
            tr.portrait.unit = who.unit;
            tr.portrait.model = who.model;
        }
        tr.portrait.placed = c.i(2) > 0 && portraits_->portrait(std::int32_t(c.i(2))) && !native_switch("OMC_PLACED_PORTRAIT_OLD");
        transmissions_.push_back(std::move(tr));
        const bool placed = transmissions_.back().portrait.placed;
        const bool in_portrait = placed && film > 0.0 && film_in_portrait(std::int32_t(c.i(2)));
        if (placed && (in_portrait || film <= 0.0) && !native_switch("OMC_LINE_FACE_OLD")) {
            marks_.lines[std::int64_t(transmissions_.size()) - 1] = {std::int32_t(c.i(2)), in_portrait};
            seat_lines();
        }
        if (!ending_.film.empty() && ending_.film_start == tr_start && (film > 0.0 || native_switch("OMC_FILM_CLEAR_OLD"))) ending_.film_end = tr_start + n;
        note_audience(c);
        note_speaking_line(c.i(1));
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
            const std::int64_t source = rt_.vm().add_object(std::move(o));
            note_speaking_source(c, source);
            return Value::of_handle(source);
        });
    }
    vm.bind("PortraitGetGame", [](NativeCall&) { return Value::of_int(kGamePortrait); });
    vm.bind("TransmissionLastSent", [this](NativeCall&) { return Value::of_int(std::int64_t(transmissions_.size())); });
    vm.bind("TransmissionWait", [this](NativeCall& c) {
        const std::int64_t id = c.i(0);
        if (id < 1 || id > std::int64_t(transmissions_.size())) return Value{};
        const std::int64_t until = transmissions_[std::size_t(id - 1)].end_tick + seconds_ticks(c.f(1));
        if (until > rt_.vm().now()) c.wait_ticks(until - rt_.vm().now());
        return Value{};
    });
}

void MissionScript::bind_scenes() {
    script::Vm& vm = rt_.vm();
    auto fade = [this](const char* what) {
        return [this, what](NativeCall& c) {
            const std::int64_t n = seconds_ticks(c.f(1));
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
        apply_camera_info(c.i(0), c.i(1), c.argc > 2 ? c.f(2) : 0.0, c.argc > 4 ? c.f(4) / 100.0 : 0.0,
                          c.argc < 6 || c.b(5) || native_switch("OMC_MISSION_CAMERA_OLD"));
        return Value{};
    });
    vm.bind("CameraPan", [this](NativeCall& c) {
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1));
        if (p && c.i(0) == 1 && !env_flag("OMC_SCRIPT_CAMERA_OLD")) {
            camera_.x = p->x;
            camera_.y = p->y;
            ++camera_.seq;
            CameraStep s;
            s.aimed = true;
            s.x = p->x;
            s.y = p->y;
            s.seconds = c.argc > 2 ? c.f(2) : 0.0;
            s.slow_part = c.argc > 4 ? c.f(4) / 100.0 : 0.0;
            step_camera(std::move(s));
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
}

bool MissionScript::objective_shown(std::int64_t id, int player) const {
    if (id < 1 || id > std::int64_t(objectives_.size()) || !objectives_[std::size_t(id - 1)].shown) return false;
    const auto it = marks_.objective_players.find(id);
    return it == marks_.objective_players.end() || any_player(player) || player == kPlayers || (it->second & player_bit(player));
}

void MissionScript::show_objective(std::int64_t id, PlayerMask players, bool on) {
    Objective& o = objectives_[std::size_t(id - 1)];
    const auto it = marks_.objective_players.find(id);
    PlayerMask seen = !o.shown ? 0 : it == marks_.objective_players.end() ? kAllPlayers : it->second;
    seen = on ? (seen | players) : (seen & ~players);
    o.shown = seen != 0;
    if (seen == 0 || seen == kAllPlayers) marks_.objective_players.erase(id);
    else marks_.objective_players[id] = seen;
}

void MissionScript::bind_objectives() {
    script::Vm& vm = rt_.vm();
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
    vm.bind("ObjectiveCreateForPlayers", [this, create](NativeCall& c) {
        const Value id = create(c);
        if (c.argc > 4 && !native_switch("OMC_OBJECTIVE_PLAYERS_OLD")) show_objective(id.i, ~players_of(c.i(4)), false);
        return id;
    });
    vm.bind("ObjectiveLastCreated", [this](NativeCall&) { return Value::of_int(std::int64_t(objectives_.size())); });
    vm.bind("ObjectiveDestroy", [obj](NativeCall& c) {
        if (Objective* o = obj(c.i(0))) o->destroyed = true;
        return Value{};
    });
    vm.bind("ObjectiveShow", [this, obj](NativeCall& c) {
        Objective* o = obj(c.i(0));
        if (o && native_switch("OMC_OBJECTIVE_PLAYERS_OLD")) o->shown = c.b(2);
        else if (o) show_objective(c.i(0), players_of(c.i(1)), c.b(2));
        return Value{};
    });
    vm.bind("ObjectiveVisible", [this, obj](NativeCall& c) {
        Objective* o = obj(c.i(0));
        return Value::of_bool(o && !o->destroyed && objective_shown(c.i(0), int(c.i(1))));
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

void MissionScript::bind_presentation() {
    bind_transmissions();
    bind_scenes();
    bind_objectives();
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
                    v.i = script::whole_number(std::strtod(a2->c_str(), nullptr) * script::kFixedOne);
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
    if (hub_.screens.banks_deleted.count(file)) return false;
    if (bank_files_) {
        const BankFile* b = find_bank_file(*bank_files_, file);
        if (!b) b = find_bank_file(*bank_files_, room_bank_name(file));
        if (b) xml = b->text;
        return b != nullptr;
    }
    std::ifstream f(omc::platform::u8path(bank_dir_ + "/" + file), std::ios::binary);
    if (!f) f.open(omc::platform::u8path(bank_dir_ + "/" + room_bank_name(file)), std::ios::binary);
    if (!f) return false;
    xml.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return !f.bad();
}

void MissionScript::write_bank(const BankStore& b) {
    note_save_bank(bank_file_name(b.name, b.player));
    hub_.screens.banks_deleted.erase(bank_file_name(b.name, b.player));
    if (bank_files_old()) {
        if (bank_writes_ && !bank_dir_.empty() && !write_replacing(bank_dir_ + "/" + bank_file_name(b.name, b.player), b.to_xml()))
            rt_.log("bank_error", "not written " + b.name);
        return;
    }
    if (!bank_name_allowed(b.name)) {
        rt_.log("bank_error", "name refused " + b.name);
        return;
    }
    const std::string file = bank_file_name(b.name, b.player), text = b.to_xml();
    if (!rt_.vm().first_run_version()) saved_banks_[file] = text;
    if (bank_dir_.empty()) return;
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
    if (!write_bank_file(bank_dir_, file, text)) {
        ++bank_write_failures_;
        unwritten_banks_[file] = text;
    } else {
        written_banks_[file] = {true, text};
        unwritten_banks_.erase(file);
    }
}

BankStore* MissionScript::bank_store(std::int64_t handle) {
    const BankObj* b = rt_.vm().as<BankObj>(handle);
    if (!b) return nullptr;
    auto it = banks_.find(b->key);
    return it == banks_.end() ? nullptr : &it->second;
}

void MissionScript::bind_bank_files() {
    script::Vm& vm = rt_.vm();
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
    vm.bind("BankName", [this](NativeCall& c) {
        BankStore* b = bank_store(c.i(0));
        return b ? Value::of_string(b->name) : Value{};
    });
    vm.bind("BankPlayer", [this](NativeCall& c) {
        BankStore* b = bank_store(c.i(0));
        return Value::of_int(b ? b->player : 0);
    });
    vm.bind("BankSave", [this](NativeCall& c) {
        BankStore* b = bank_store(c.i(0));
        if (!b) return Value{};
        b->exists = true;
        rt_.log("bank", "save " + b->name);
        write_bank(*b);
        return Value{};
    });
    vm.bind("BankRemove", [this](NativeCall& c) {
        if (BankStore* b = bank_store(c.i(0))) {
            b->sections.clear();
            b->exists = false;
        }
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "BankRemove", [this](NativeCall& c) {
        if (BankStore* b = bank_store(c.i(0))) remove_bank(*b);
        return Value{};
    });
    vm.bind("BankVerify", [](NativeCall&) { return Value::of_bool(true); });
    vm.bind("BankWait", [](NativeCall&) { return Value{}; });
    vm.bind("BankOptionSet", [](NativeCall&) { return Value{}; });
}

void MissionScript::bind_bank_sections() {
    script::Vm& vm = rt_.vm();
    vm.bind("BankSectionCount", [this](NativeCall& c) {
        BankStore* b = bank_store(c.i(0));
        return Value::of_int(b ? std::int64_t(b->sections.size()) : 0);
    });
    vm.bind("BankSectionExists", [this](NativeCall& c) {
        BankStore* b = bank_store(c.i(0));
        return Value::of_bool(b && b->section(c.s(1), false));
    });
    vm.bind("BankSectionCreate", [this](NativeCall& c) {
        if (BankStore* b = bank_store(c.i(0))) b->section(c.s(1), true);
        return Value{};
    });
    vm.bind("BankSectionName", [this](NativeCall& c) {
        BankStore* b = bank_store(c.i(0));
        const std::int64_t k = c.i(1);
        if (!b || k < 1 || k > std::int64_t(b->sections.size())) return Value{};
        return Value::of_string(b->sections[std::size_t(k - 1)].first);
    });
    vm.bind("BankSectionRemove", [this](NativeCall& c) {
        if (BankStore* b = bank_store(c.i(0)))
            for (std::size_t k = 0; k < b->sections.size(); ++k)
                if (b->sections[k].first == c.s(1)) {
                    b->sections.erase(b->sections.begin() + std::ptrdiff_t(k));
                    break;
                }
        return Value{};
    });
    vm.bind("BankKeyCount", [this](NativeCall& c) {
        BankStore* b = bank_store(c.i(0));
        auto* keys = b ? b->section(c.s(1), false) : nullptr;
        return Value::of_int(keys ? std::int64_t(keys->size()) : 0);
    });
    vm.bind("BankKeyName", [this](NativeCall& c) {
        BankStore* b = bank_store(c.i(0));
        auto* keys = b ? b->section(c.s(1), false) : nullptr;
        const std::int64_t k = c.i(2);
        if (!keys || k < 1 || k > std::int64_t(keys->size())) return Value{};
        return Value::of_string((*keys)[std::size_t(k - 1)].first);
    });
    vm.bind("BankKeyExists", [this](NativeCall& c) {
        BankStore* b = bank_store(c.i(0));
        return Value::of_bool(b && b->value(c.s(1), c.s(2), false));
    });
    vm.bind("BankKeyRemove", [this](NativeCall& c) {
        BankStore* b = bank_store(c.i(0));
        auto* keys = b ? b->section(c.s(1), false) : nullptr;
        if (keys)
            for (std::size_t k = 0; k < keys->size(); ++k)
                if ((*keys)[k].first == c.s(2)) {
                    keys->erase(keys->begin() + std::ptrdiff_t(k));
                    break;
                }
        return Value{};
    });
}

void MissionScript::bind_bank_values() {
    script::Vm& vm = rt_.vm();
    auto setter = [this](BankStoreValue::Type type) {
        return [this, type](NativeCall& c) {
            BankStore* b = bank_store(c.i(0));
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
    vm.bind("BankValueSetFromPoint", [this](NativeCall& c) {
        BankStore* b = bank_store(c.i(0));
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(3));
        if (!b || !p) return Value{};
        BankStoreValue* v = b->value(c.s(1), c.s(2), true);
        v->type = BankStoreValue::Type::Point;
        v->x = p->x;
        v->y = p->y;
        return Value{};
    });
    auto getter = [this](bool want_string) {
        return [this, want_string](NativeCall& c) {
            BankStore* b = bank_store(c.i(0));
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
    vm.bind("BankValueGetAsPoint", [this](NativeCall& c) {
        BankStore* b = bank_store(c.i(0));
        BankStoreValue* v = b ? b->value(c.s(1), c.s(2), false) : nullptr;
        if (!v || v->type != BankStoreValue::Type::Point) return Value{};
        return Value::of_handle(rt_.make_point(v->x, v->y));
    });
}

void MissionScript::bind_banks() {
    bind_bank_files();
    bind_bank_sections();
    bind_bank_values();
}

}
