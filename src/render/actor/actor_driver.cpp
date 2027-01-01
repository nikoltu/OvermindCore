#include "actor_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "omc/core/env_once.hpp"
#include "omc/data/actor_model.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/upgrades.hpp"
#include "omc/render/actor_rules.hpp"
#include "omc/render/actor_support.hpp"
#include "omc/render/anim_select.hpp"
#include "omc/render/audio_sink.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/quality.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/weapon.hpp"
#include "omc/sim/world.hpp"

namespace omc::render {

static bool burrow_state(const sim::Unit& u) { return u.burrow_timer.raw() > 0 ? u.burrow_to : u.burrowed; }
static bool depot_state(const sim::Unit& u) { return u.depot_timer.raw() > 0 ? u.depot_to : u.lowered; }

static std::vector<std::pair<std::string, std::string>> creation_ctx(
    const ActorInstance& a, int player, const std::function<int(int, const std::string&)>& validate) {
    std::vector<std::pair<std::string, std::string>> ctx;
    if (!validate) return ctx;
    static const bool kUnitOld = std::getenv("OMC_CREATION_VALIDATE_UNIT_OLD") != nullptr;
    for (const ActorEventRule& r : a.event_rules) {
        for (const auto& f : r.filters) {
            static const bool kUnitFiltersOld = std::getenv("OMC_UNIT_RULE_FILTERS_OLD") != nullptr;
            const bool unit = !kUnitFiltersOld && f.first == "ValidateUnit" && !(kUnitOld && r.head == "ActorCreation");
            if ((f.first != "ValidatePlayer" && !unit) || f.second.empty()) continue;
            bool have = false;
            for (const auto& c : ctx)
                if (c.first == f.first && c.second == f.second) have = true;
            if (!have && validate(player, f.second) == 1) ctx.emplace_back(f.first, f.second);
        }
    }
    return ctx;
}

static std::uint64_t mix64(std::uint64_t x) {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

float presentation_random(std::uint32_t unit, std::uint32_t count, std::uint64_t salt) {
    const std::uint64_t h = mix64((std::uint64_t(unit) + 1) * 0xD6E8FEB86659FD93ull ^ (std::uint64_t(count) << 20) ^ salt);
    return float(h & 0xFFFFFFu) / float(0x1000000u);
}

static ActorDriver::FidgetSpec read_fidget_spec(const data::Catalog& cat, const std::string& unit) {
    ActorDriver::FidgetSpec fs;
    std::map<std::string, double> chance;
    auto scan = [&](const auto& nodes) {
        for (const core::XmlNode& fn : nodes) {
            if (fn.name != "Fidget") continue;
            auto take = [&](const char* name, double& out) {
                if (const std::string* a = fn.attr(name)) out = std::atof(a->c_str());
                for (const core::XmlNode& c : fn.children)
                    if (c.name == name)
                        if (const std::string* v = c.attr("value")) out = std::atof(v->c_str());
            };
            take("DelayMin", fs.delay_min);
            take("DelayMax", fs.delay_max);
            take("TurnAngle", fs.turn_angle);
            take("TurningRate", fs.turning_rate);
            for (const core::XmlNode& c : fn.children)
                if (c.name == "ChanceArray")
                    if (const std::string* v = c.attr("value")) chance[c.attr_or("index", "")] = std::atof(v->c_str());
        }
    };
    if (const auto* d = cat.tag_default_nodes("CUnit")) scan(*d);
    scan(cat.resolved("CUnit", unit));
    fs.w_anim = chance["Anim"];
    fs.w_idle = chance["Idle"];
    fs.w_turn = chance["Turn"];
    fs.w_move = chance["Move"];
    if (fs.delay_min > fs.delay_max) fs.delay_min = fs.delay_max;
    return fs;
}

static const std::string& fired_weapon_of(const sim::Unit& u, const sim::Unit& tgt) {
    const std::uint32_t plane_bit = tgt.flying ? 2u : 1u;
    const bool w1 = (u.wpn_target_filter & plane_bit) != 0;
    const bool w2 = u.wpn2_damage.raw() > 0 && (u.wpn2_target_filter & plane_bit) != 0;
    if (w2 && (!w1 || u.wpn2_range > u.wpn_range)) return u.wpn2_id;
    return u.wpn_id;
}

static float wrap_pi(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

void trace_drops(const std::string& actor, const std::map<std::string, std::size_t>& dropped) {
    static const bool kTrace = std::getenv("OMC_ACTOR_DROP_TRACE") != nullptr;
    if (!kTrace) return;
    static std::set<std::pair<std::string, std::string>> told;
    for (const auto& d : dropped)
        if (told.emplace(actor, d.first).second) std::fprintf(stderr, "[actordrop] %s: %s\n", actor.c_str(), d.first.c_str());
}

std::map<std::string, std::map<std::string, std::size_t>> ActorDriver::dropped_by_unit(const sim::World& world) const {
    std::map<std::string, std::map<std::string, std::size_t>> out;
    for (std::size_t i = 0; i < actors.size() && i < world.units().size(); ++i)
        for (const auto& d : actors[i].dropped_verbs) out[world.units()[i].catalog_id][d.first] += d.second;
    return out;
}

static std::string model_link_of(const data::Catalog& cat, const std::string& unit) {
    const std::string actor = data::unit_actor_id(cat, unit);
    if (!cat.find("CActorUnit", actor)) return std::string();
    const std::string link = cat.scalar("CActorUnit", actor, "Model").value_or(std::string());
    const std::string id = cat.expand_actor_tokens(link, cat.actor_unit_name(actor, "CActorUnit"), actor);
    return id.empty() ? actor : id;
}

static bool burrow_finish_old() {
    static const bool old = std::getenv("OMC_BURROW_FINISH_OLD") != nullptr;
    return old;
}

void ActorDriver::observe_upgrades(const sim::World& world) {
    const std::vector<sim::Unit>& units = world.units();
    static const bool kUpgradeEvents = std::getenv("OMC_NO_UPGRADE_EVENTS") == nullptr;
    if (kUpgradeEvents && validate_player) {
        std::set<int> players;
        for (const sim::Unit& u : units)
            if (u.alive && u.player >= 0) players.insert(u.player);
        for (int p : players) {
            const std::vector<std::string>& done = world.researched(p);
            std::size_t& seen = upgrades_seen[p];
            for (std::size_t k = sim::RuleAccess::upgrades_below(world, p, std::uint32_t(seen)); k < done.size(); ++k) {
                if (data::is_script_write(done[k])) continue;
                for (std::size_t i = 0; i < units.size() && i < shadows.size(); ++i)
                    if (shadows[i].known && units[i].alive && units[i].player == p)
                        actors[i].raise("Upgrade", done[k], "Add");
            }
            seen = sim::RuleAccess::upgrade_level(world, p);
        }
    }
}

void ActorDriver::finish_burrow(const sim::Unit& u, Shadow& s, ActorInstance& a) {
    s.burrow_finish_ms = -1.0f;
    const BurrowPair bp = burrow_pair(u.catalog_id);
    const bool down = s.burrow_finish_down;
    const std::string& abil = down ? bp.down_ability : bp.up_ability;
    if (!abil.empty())
        a.raise("AbilMorph", abil, "Finish",
                        {{"AbilKey", down ? bp.down_key : bp.up_key},
                         {"MorphFrom", down ? u.catalog_id : bp.variant},
                         {"MorphTo", down ? bp.variant : u.catalog_id}});
}

const formats::Model* ActorDriver::late_model() {
    static const formats::Model late;
    return &late;
}

const formats::Model* ActorDriver::model_of(std::uint32_t unit_id) const {
    if (unit_id >= models.size() || !models[unit_id]) return default_model;
    return models[unit_id] == late_model() ? nullptr : models[unit_id];
}

void ActorDriver::first_sight(const sim::World& world, const sim::Unit& u, Shadow& s, ActorInstance& a) {
    a.unit_body = true;
    a.model = model_of(u.id);
    a.rules = (u.id < rules.size() && rules[u.id]) ? rules[u.id] : default_rules;
    a.seed = u.id + 1;
    if (unit_rules && !u.catalog_id.empty()) a.bind_event_rules(unit_rules(u.catalog_id));
    if (sub_actor_rules) a.child_rules = sub_actor_rules;
    if (harvest_ability && !u.catalog_id.empty())
        a.harvest_abil = harvest_ability(u.catalog_id);
    static const bool kPlacedOld = std::getenv("OMC_PLACED_BIRTH_OLD") != nullptr;
    const bool placed_unit = !kPlacedOld && u.id < placed.size() && placed[u.id];
    if (!placed_unit && a.model && select_sequence(*a.model, a.tokens_of(AnimState::Birth), a.seed) >= 0)
        a.trigger(AnimState::Birth);
    else
        a.has_oneshot = false;
    if (!a.has_oneshot && a.model) {
        const int seq = a.sequence_of(a.current());
        const float len = clip_len(*a.model, seq);
        uint64_t h = (uint64_t(u.id) + 1) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 32;
        a.clock = float(h & 0xFFFFFFu) / float(0x1000000u) * len;
    }
    if (u.id < spawn_facing_set.size() && spawn_facing_set[u.id]) {
        a.facing = spawn_facing[u.id];
        a.facing_known = true;
        static const bool kFirstFacingOld = std::getenv("OMC_FIRST_FACING_OLD") != nullptr;
        if (!kFirstFacingOld && u.speed.raw() != 0 && u.facing.raw() != 0) a.facing = float(u.facing.to_double());
    } else if (!(u.attributes & sim::kAttrStructure)) {
        a.facing = float(u.facing.to_double());
        a.facing_known = true;
    }
    if (!s.created_raised && u.alive && !u.constructing && world.tick() > 0)
        a.raise("UnitBirth", u.catalog_id, placed_unit ? "Suppressed" : "Normal", {{"ExactSub", "1"}});
    if (!s.created_raised) {
        a.raise("ActorCreation", u.catalog_id, std::string(), creation_ctx(a, u.player, validate_player));
        s.created_raised = true;
        if (u.alive && !unit_creation_old()) a.raise("UnitCreation", u.catalog_id, std::string(), creation_ctx(a, u.player, validate_player));
        if (u.constructing) a.raise("UnitConstruction", u.catalog_id, "Start");
    }
    s.known = true;
    s.alive = u.alive;
    s.constructing = u.constructing;
    s.moving = false;
    s.x = u.x; s.y = u.y; s.cooldown = u.cooldown; s.cast_count = u.cast_count;
    s.flying = u.flying;
    s.burrowed = burrow_state(u);
    static const bool kFirstEdgeOld = std::getenv("OMC_BURROW_FIRST_EDGE_OLD") != nullptr;
    if (!kFirstEdgeOld && u.burrow_timer.raw() > 0) s.burrowed = !u.burrow_to;
    if (!kFirstEdgeOld && u.burrow_timer.raw() <= 0 && u.burrowed && burrow_pair && !u.catalog_id.empty()) {
        const BurrowPair bp = burrow_pair(u.catalog_id);
        if (!bp.variant.empty()) a.raise("UnitBirth", bp.variant, std::string());
    }
    s.lowered = u.lowered;
    if (u.lowered && depot_pair && unit_rules && !u.catalog_id.empty()) {
        const BurrowPair dp = depot_pair(u.catalog_id);
        if (!dp.variant.empty()) {
            a.bind_event_rules(unit_rules(dp.variant));
            a.raise("UnitBirth", dp.variant, std::string());
        }
    }
    if (u.flying && u.alive) a.set_air_activity(false);
    if (u.alive && !u.constructing && !u.lowered) a.apply_birth_groups(u.catalog_id);
}

void ActorDriver::burrow_edge(const sim::Unit& u, Shadow& s, ActorInstance& a) {
    if (u.alive && burrow_state(u) != s.burrowed && burrow_pair && !u.catalog_id.empty()) {
        const BurrowPair bp = burrow_pair(u.catalog_id);
        if (!bp.down_ability.empty() && !bp.variant.empty()) {
            const bool down = burrow_state(u);
            const std::string& abil = down ? bp.down_ability : bp.up_ability;
            const std::string& key = down ? bp.down_key : bp.up_key;
            const std::string& from = down ? u.catalog_id : bp.variant;
            const std::string& to = down ? bp.variant : u.catalog_id;
            if (down) a.raise("UnitBirth", bp.variant, std::string(), {{"MorphEdge", "1"}});
            const std::vector<std::pair<std::string, std::string>> ctx = {
                {"AbilKey", key}, {"MorphFrom", from}, {"MorphTo", to}};
            if (!abil.empty()) {
                s.burrow_finish_ms = u.burrow_timer.raw() > 0 ? float(u.burrow_timer.to_double() * 1000.0)
                                                               : float(down ? bp.down_ms : bp.up_ms);
                std::vector<std::pair<std::string, std::string>> fctx = ctx;
                if (s.burrow_finish_ms > 0.0f) fctx.push_back({"FitMs", std::to_string(s.burrow_finish_ms)});
                a.raise("AbilMorph", abil, "Start", fctx);
                s.burrow_finish_down = down;
                s.burrow_sim_timed = u.burrow_timer.raw() > 0;
                static const bool kFitOld = std::getenv("OMC_BURROW_ANIM_FIT_OLD") != nullptr;
                if (!kFitOld) a.fit_next_ms = s.burrow_finish_ms;
            }
        }
    }
}

void ActorDriver::depot_edge(const sim::Unit& u, Shadow& s, ActorInstance& a, float dt_ms) {
    auto depot_finish = [&](const BurrowPair& dp) {
        const bool down = s.depot_finish_down;
        s.depot_finish_ms = -1.0f;
        const std::string& from = down ? u.catalog_id : dp.variant;
        const std::string& to = down ? dp.variant : u.catalog_id;
        if (unit_rules) a.bind_event_rules(unit_rules(to));
        a.raise("AbilMorph", down ? dp.down_ability : dp.up_ability, "Finish",
                {{"MorphFrom", from}, {"MorphTo", to}});
    };
    if (depot_pair && !u.catalog_id.empty() &&
        (depot_state(u) != s.lowered || s.depot_finish_ms >= 0.0f)) {
        const BurrowPair dp = depot_pair(u.catalog_id);
        if (!dp.variant.empty()) {
            if (u.alive && depot_state(u) != s.lowered) {
                if (s.depot_finish_ms >= 0.0f) depot_finish(dp);
                const bool down = depot_state(u);
                s.depot_finish_ms = u.depot_timer.raw() > 0 ? float(u.depot_timer.to_double() * 1000.0)
                                                         : float(down ? dp.down_ms : dp.up_ms);
                std::vector<std::pair<std::string, std::string>> dctx = {{"MorphFrom", down ? u.catalog_id : dp.variant},
                                                                         {"MorphTo", down ? dp.variant : u.catalog_id}};
                if (s.depot_finish_ms > 0.0f) dctx.push_back({"FitMs", std::to_string(s.depot_finish_ms)});
                a.raise("AbilMorph", down ? dp.down_ability : dp.up_ability, "Start", dctx);
                s.depot_finish_down = down;
                s.depot_sim_timed = u.depot_timer.raw() > 0;
            } else if (s.depot_finish_ms >= 0.0f) {
                if (!burrow_finish_old() && s.depot_sim_timed) {
                    if (u.depot_timer.raw() <= 0) depot_finish(dp);
                } else {
                    s.depot_finish_ms -= dt_ms;
                    if (s.depot_finish_ms <= 0.0f) depot_finish(dp);
                }
            }
        }
    }
    s.lowered = depot_state(u);
}

void ActorDriver::resource_edges(const sim::Unit& u, Shadow& s, ActorInstance& a) {
    if (u.is_gas && !a.event_rules.empty() && (u.resource_left > 0 || s.res_depleted >= 0 || s.res_cap > 0)) {
        const int depleted = u.resource_left > 0 ? 0 : 1;
        if (depleted != s.res_depleted) {
            const char* want = depleted ? "Deplete" : "Restore";
            for (const ActorEventRule& rr : a.event_rules)
                if (rr.head == "Behavior" && rr.sub == want) {
                    const std::string subject = rr.subject;
                    a.raise("Behavior", subject, want);
                    break;
                }
            s.res_depleted = depleted;
        }
    }
    static const bool kPowerLevel = std::getenv("OMC_NO_POWER_LEVEL") == nullptr;
    if (kPowerLevel && u.alive && !a.event_rules.empty() && u.needs_power && u.power_managed) {
        const int down = sim::power_disabled(u) ? 1 : 0;
        if (down != s.power_down && !(s.power_down < 0 && down == 0)) {
            const std::string* subj = nullptr;
            for (const ActorEventRule& rr : a.event_rules)
                if (rr.head == "BehaviorLevel" && rr.subject.rfind("PowerUser", 0) == 0) { subj = &rr.subject; break; }
            if (subj) {
                const std::string subject = *subj;
                a.raise("BehaviorLevel", subject, down ? "Start" : "Stop", {{"Level", "0"}});
            }
        }
        s.power_down = down;
    }
    if (u.resource_left > 0 && !a.event_rules.empty()) {
        if (u.resource_left > s.res_cap) s.res_cap = u.resource_left;
        constexpr int kStages = 4;
        int level = int((std::int64_t(u.resource_left) * kStages) / std::max<std::int64_t>(1, s.res_cap));
        if (level >= kStages) level = kStages - 1;
        static const char* const kForceLevel = std::getenv("OMC_RES_LEVEL");
        if (kForceLevel) level = std::atoi(kForceLevel);
        if (level != s.res_level) {
            const std::string* subj = nullptr;
            for (const ActorEventRule& rr : a.event_rules)
                if (rr.head == "BehaviorLevel" && rr.sub == "Start") { subj = &rr.subject; break; }
            if (subj) {
                const std::string subject = *subj;
                if (s.res_level >= 0) a.raise("BehaviorLevel", subject, "Stop", {{"Level", std::to_string(s.res_level)}});
                a.raise("BehaviorLevel", subject, "Start", {{"Level", std::to_string(level)}});
            }
            if (OMC_ENV_ONCE("OMC_RES_TRACE"))
                std::fprintf(stderr, "res level: %s left %d cap %d level %d rules %zu subject %s\n", u.catalog_id.c_str(), int(u.resource_left),
                             int(s.res_cap), level, a.event_rules.size(), subj ? subj->c_str() : "(none)");
            s.res_level = level;
        }
    }
}

void ActorDriver::look_targets(const sim::World& world, const sim::Unit& u, ActorInstance& a) {
    const std::vector<sim::Unit>& units = world.units();
    static const bool kLookAtOld = std::getenv("OMC_LOOKAT_OLD") != nullptr;
    if (!kLookAtOld && !u.catalog_id.empty() && a.lookat_for != u.catalog_id) {
        a.lookat_for = u.catalog_id;
        a.lookats.clear();
        if (unit_lookats)
            for (LookAtDef& d : unit_lookats(u.catalog_id)) {
                LookAtState ls;
                ls.def = std::move(d);
                a.lookats.push_back(std::move(ls));
            }
    }
    if (!kLookAtOld && !a.lookats.empty()) {
        std::uint32_t aim = u.target;
        static const bool kLockOld = std::getenv("OMC_LOOKAT_LOCK_OLD") != nullptr;
        if (turret_lock_target && !kLockOld) {
            const std::uint32_t lk = turret_lock_target(u.id);
            if (lk != sim::kNoTarget) aim = lk;
        }
        const bool target_live = u.alive && aim != sim::kNoTarget && size_t(aim) < units.size() && units[aim].alive;
        if (target_live) a.look_target_unit = aim;
        if (target_live != a.turret_target_set) {
            a.turret_target_set = target_live;
            const std::string tid = catalog && !u.wpn_id.empty() ? catalog->weapon_turret(u.catalog_id, u.wpn_id) : std::string();
            if (!tid.empty())
                for (const ActorEventRule& rr : a.event_rules)
                    if (rr.head == "TurretTarget" && rr.subject == tid) {
                        a.raise("TurretTarget", tid, target_live ? "Set" : "Clear");
                        break;
                    }
        }
    }
}

void ActorDriver::weapon_start(const sim::World& world, const sim::Unit& u, Shadow& s, ActorInstance& a) {
    const std::vector<sim::Unit>& units = world.units();
    static const bool kElevationOld = std::getenv("OMC_ATTACK_ELEVATION_OLD") != nullptr;
    std::string weapon_subject = u.catalog_id;
    std::vector<std::pair<std::string, std::string>> wctx;
    if (!kElevationOld && u.target != sim::kNoTarget && size_t(u.target) < units.size()) {
        const sim::Unit& tg = units[u.target];
        const std::string& wid = fired_weapon_of(u, tg);
        if (!wid.empty()) weapon_subject = wid;
        const double dx = (tg.x - u.x).to_double(), dy = (tg.y - u.y).to_double();
        const double ground = std::sqrt(dx * dx + dy * dy);
        const double zs = unit_height ? double(unit_height(u)) : 0.0;
        const double zt = unit_height ? double(unit_height(tg)) : 0.0;
        const double elev = std::atan2(zt - zs, ground > 1e-6 ? ground : 1e-6) * 57.29577951308232;
        const double edge = ground - u.radius.to_double() - tg.radius.to_double();
        wctx.emplace_back("WeaponTargetElevation", std::to_string(elev));
        wctx.emplace_back("WeaponTargetDistance", std::to_string(edge > 0.0 ? edge : 0.0));
        static const bool kRuleFiltersOld = std::getenv("OMC_UNIT_RULE_FILTERS_OLD") != nullptr;
        if (validate_player && !kRuleFiltersOld)
            for (const ActorEventRule& rr : a.event_rules)
                if (rr.head == "WeaponStart")
                    for (const auto& f : rr.filters)
                        if (f.first == "ValidateUnit" && validate_player(u.player, f.second) == 1) {
                            bool have = false;
                            for (const auto& c : wctx)
                                if (c.first == "ValidateUnit" && c.second == f.second) have = true;
                            if (!have) wctx.emplace_back("ValidateUnit", f.second);
                        }
    }
    s.last_weapon = weapon_subject;
    a.raise("WeaponStart", weapon_subject, "AttackStart", std::move(wctx));
}

void ActorDriver::morph_edges(const sim::World& world, const sim::Unit& u, Shadow& s, ActorInstance& a) {
    static const bool kAirMorphOld = std::getenv("OMC_AIR_MORPH_EVENTS_OLD") != nullptr;
    if (!u.flying || !kAirMorphOld) {
        const std::string& cid = world.morph_shown_id(u.id);
        const std::string mt = (morph_target && s.catalog_id == cid) ? morph_target(u.id) : std::string();
        if (!mt.empty() && s.morph_to.empty() && !cid.empty()) {
            std::vector<std::pair<std::string, std::string>> mctx = {{"MorphTo", mt}, {"MorphFrom", cid}};
            if (u.morph_timer.raw() > 0) mctx.push_back({"FitMs", std::to_string(u.morph_timer.to_double() * 1000.0)});
            static const bool kStartActorOld = std::getenv("OMC_MORPH_START_ACTOR_OLD") != nullptr;
            if (!kStartActorOld && unit_rules && mt != cid) {
                const std::vector<ActorEventRule>& nr = unit_rules(mt);
                bool created = false;
                for (const ActorEventRule& r : nr) {
                    if (r.head != "AbilMorph" || r.sub != "Start" || r.verb != "Create" || !r.args.empty()) continue;
                    bool to = false, from = false;
                    for (const auto& f : r.filters) {
                        if (f.first == "MorphTo" && f.second == mt) to = true;
                        if (f.first == "MorphFrom" && f.second == cid) from = true;
                    }
                    if (to && from) { created = true; break; }
                }
                if (created) {
                    a.raise("AbilMorph", std::string(), "Start", mctx);
                    a.slots.clear();
                    a.baseline_stopped = false;
                    a.anim_groups.clear();
                    a.birth_clips.clear();
                    for (int& cs : a.cached_seq) cs = -2;
                    a.bind_event_rules(nr);
                    a.raise("ActorCreation", mt, std::string(), creation_ctx(a, u.player, validate_player));
                    a.apply_birth_groups(mt);
                    s.reborn_start = mt;
                }
            }
            a.raise("AbilMorph", std::string(), "Start", mctx);
            if (OMC_ENV_ONCE("OMC_MORPH_TRACE")) std::fprintf(stderr, "[morph] tick %d unit %u %s start -> %s\n", world.tick(), unsigned(u.id), cid.c_str(), mt.c_str());
            s.morph_to = mt;
        } else if (mt.empty() && !s.morph_to.empty() && s.catalog_id == cid) {
            a.raise("AbilMorph", std::string(), "Cancel", {{"MorphTo", s.morph_to}, {"MorphFrom", cid}});
            s.morph_to.clear();
        }
        if (!cid.empty() && s.catalog_id != cid) {
            if (!s.catalog_id.empty()) {
                if (s.morph_to.empty())
                    a.raise("AbilMorph", std::string(), "Start",
                            {{"MorphTo", cid}, {"MorphFrom", s.catalog_id}});
                bool reborn = false;
                const bool reborn_done = !s.reborn_start.empty() && s.reborn_start == cid;
                s.reborn_start.clear();
                if (OMC_ENV_ONCE("OMC_MORPH_TRACE"))
                    std::fprintf(stderr, "[morph] tick %d unit %u id %s -> %s (start raised for '%s', rules %zu, slots %zu, groups %zu)\n", world.tick(), unsigned(u.id),
                                 s.catalog_id.c_str(), cid.c_str(), s.morph_to.c_str(), a.event_rules.size(), a.slots.size(), a.anim_groups.size());
                if (unit_rules && !reborn_done && !OMC_ENV_ONCE("OMC_MORPH_KEEP_ACTOR")) {
                    const std::vector<ActorEventRule>& nr = unit_rules(cid);
                    for (const ActorEventRule& r : nr) {
                        static const bool kRebornOld = std::getenv("OMC_MORPH_REBORN_OLD") != nullptr;
                        const bool sub_ok = r.sub == "Finish" || (!kRebornOld && r.sub == "Start");
                        if (r.head != "AbilMorph" || !sub_ok || r.verb != "Create" || !r.args.empty()) continue;
                        bool to = false, from = false;
                        for (const auto& f : r.filters) {
                            if (f.first == "MorphTo" && f.second == cid) to = true;
                            if (f.first == "MorphFrom" && f.second == s.catalog_id) from = true;
                        }
                        if (to && from) { reborn = true; break; }
                    }
                    if (reborn) {
                        a.slots.clear();
                        a.baseline_stopped = false;
                        a.anim_groups.clear();
                        a.birth_clips.clear();
                        a.look_sends.clear();
                        if (a.look_touched) {
                            a.forward_look("ClearOpacity", {});
                            a.forward_look("SetVisibility", {"1"});
                            a.look_touched = false;
                        }
                        for (int& cs : a.cached_seq) cs = -2;
                        a.bind_event_rules(nr);
                        a.raise("ActorCreation", cid, std::string(),
                                creation_ctx(a, u.player, validate_player));
                        a.apply_birth_groups(cid);
                    }
                }
                if (!reborn)
                    a.raise("AbilMorph", std::string(), "Finish",
                            {{"MorphTo", cid}, {"MorphFrom", s.catalog_id}});
            }
            s.morph_to.clear();
            s.catalog_id = cid;
        }
    }
}

void ActorDriver::heading(const sim::World& world, const sim::Unit& u, Shadow& s, ActorInstance& a) {
    const std::vector<sim::Unit>& units = world.units();
    const bool immobile_placed = u.speed.raw() == 0 && !u.flying &&
                                 u.id < spawn_facing_set.size() && spawn_facing_set[u.id];
    const double dx = immobile_placed ? 0.0 : (u.x - s.x).to_double();
    const double dy = immobile_placed ? 0.0 : (u.y - s.y).to_double();
    static const bool kKeepHeading = std::getenv("OMC_MINING_KEEPS_HEADING") != nullptr;
    static const bool kSimFacingOld = std::getenv("OMC_ANIM_SIM_FACING_OLD") != nullptr;
    const bool mining = u.mine_cd.raw() > 0 && size_t(u.gather_target) < units.size() && !kKeepHeading;
    if (mining) s.sim_facing_follow = false;
    if (!kSimFacingOld && !immobile_placed && !mining && s.sim_facing_seen && u.facing.raw() != s.sim_facing_raw)
        s.sim_facing_follow = true;
    static const bool kJumpOld = std::getenv("OMC_JUMP_HEADING_OLD") != nullptr;
    const bool put_elsewhere = !kJumpOld && dx * dx + dy * dy > 9.0;
    static const bool kTurnHoldOld = std::getenv("OMC_FIDGET_TURN_HOLD_OLD") != nullptr;
    const bool keep_idle_turn = !kTurnHoldOld && dx == 0.0 && dy == 0.0 && u.target == sim::kNoTarget && u.facing.raw() == s.sim_facing_raw;
    if (!kSimFacingOld && !immobile_placed && !mining && s.sim_facing_follow && !keep_idle_turn) {
        a.facing = float(u.facing.to_double());
        a.facing_known = true;
    } else if ((dx != 0.0 || dy != 0.0) && !put_elsewhere) {
        a.facing = std::atan2(float(dy), float(dx));
        a.facing_known = true;
    } else if (u.mine_cd.raw() > 0 && size_t(u.gather_target) < units.size() && !kKeepHeading) {
        const double tx = (units[u.gather_target].x - u.x).to_double();
        const double ty = (units[u.gather_target].y - u.y).to_double();
        if (tx != 0.0 || ty != 0.0) {
            a.facing = std::atan2(float(ty), float(tx));
            a.facing_known = true;
        }
    } else if (!immobile_placed && u.target != sim::kNoTarget &&
               size_t(u.target) < units.size() && units[u.target].alive) {
        const double tx = (units[u.target].x - u.x).to_double();
        const double ty = (units[u.target].y - u.y).to_double();
        if (tx != 0.0 || ty != 0.0) {
            a.facing = std::atan2(float(ty), float(tx));
            a.facing_known = true;
        }
    }
    s.sim_facing_raw = std::int32_t(u.facing.raw());
    s.sim_facing_seen = true;
}

void ActorDriver::fidget(const sim::Unit& u, Shadow& s, ActorInstance& a, float dt_ms) {
    static const bool kFidgetOld = std::getenv("OMC_UNIT_FIDGET_OLD") != nullptr;
    if (!kFidgetOld && catalog && !u.catalog_id.empty()) {
        auto sit = fidget_specs.find(u.catalog_id);
        if (sit == fidget_specs.end()) sit = fidget_specs.emplace(u.catalog_id, read_fidget_spec(*catalog, u.catalog_id)).first;
        const FidgetSpec& fs = sit->second;
        bool slot_busy = false;
        for (const AnimSlot& sl : a.slots)
            if (!sl.global) slot_busy = true;
        const bool idle = u.alive && !a.dead && !u.constructing && !u.loaded && !s.moving && !a.has_oneshot && !slot_busy &&
                          u.cooldown.raw() == 0 && u.target == sim::kNoTarget && !u.burrowed && u.burrow_timer.raw() <= 0 &&
                          u.morph_timer.raw() <= 0 && u.mine_cd.raw() <= 0 && (u.speed.raw() > 0 || u.flying) &&
                          (a.baseline == AnimState::Stand || a.baseline == AnimState::FlyStand);
        if (!idle || fs.delay_max <= 0.0) {
            s.fidget_left_ms = -1.0f;
            s.turn_active = false;
        } else {
            auto arm = [&]() {
                const float r = presentation_random(u.id, s.fidget_count, 0x1111ull);
                s.fidget_left_ms = float((fs.delay_min + (fs.delay_max - fs.delay_min) * double(r)) * 1000.0);
            };
            if (s.fidget_left_ms < 0.0f) {
                arm();
            } else {
                s.fidget_left_ms -= dt_ms;
                if (s.fidget_left_ms <= 0.0f) {
                    const double total = fs.w_anim + fs.w_idle + fs.w_turn + fs.w_move;
                    const double pick = total > 0.0 ? double(presentation_random(u.id, s.fidget_count, 0x2222ull)) * total : 0.0;
                    if (total > 0.0 && pick < fs.w_anim) {
                        a.raise("UnitFidget", u.catalog_id);
                    } else if (total > 0.0 && pick >= fs.w_anim + fs.w_idle && pick < fs.w_anim + fs.w_idle + fs.w_turn && a.facing_known) {
                        const float swing = (presentation_random(u.id, s.fidget_count, 0x3333ull) * 2.0f - 1.0f) * float(fs.turn_angle) * 0.017453293f;
                        s.turn_target = a.facing + swing;
                        s.turn_active = true;
                    }
                    ++s.fidget_count;
                    arm();
                }
            }
            if (s.turn_active) {
                const float rate = float(fs.turning_rate > 0.0 ? fs.turning_rate : 90.0) * 0.017453293f;
                const float step = rate * dt_ms / 1000.0f;
                const float diff = wrap_pi(s.turn_target - a.facing);
                if (std::fabs(diff) <= step) {
                    a.facing = s.turn_target;
                    s.turn_active = false;
                } else {
                    a.facing += diff > 0.0f ? step : -step;
                }
            }
        }
    }
}

void ActorDriver::cargo_edge(const sim::World& world, const sim::Unit& u, Shadow& s, ActorInstance& a, bool sim_ticked) {
    const std::vector<sim::Unit>& units = world.units();
    static const bool kCargoOld = std::getenv("OMC_CARGO_ANIM_OLD") != nullptr;
    if (!kCargoOld && sim_ticked && catalog && u.loaded != s.loaded) {
        if (u.loaded) {
            std::string ability;
            if (u.transport_id != sim::kNoTarget && size_t(u.transport_id) < units.size()) {
                const std::string& tid = units[u.transport_id].catalog_id;
                auto tit = transport_abilities.find(tid);
                if (tit == transport_abilities.end()) tit = transport_abilities.emplace(tid, catalog->transport_ability(tid)).first;
                ability = tit->second;
            }
            s.cargo_ability = ability;
            if (!ability.empty()) a.raise("AbilTransport", ability, "CargoLoad");
        } else {
            if (!s.cargo_ability.empty()) {
                a.raise("AbilTransport", s.cargo_ability, "CargoUnload");
                if (s.cargo_ability == "CommandCenterTransport")
                    a.raise("Effect", "CCUnloadDummy", "Start", {{"ValidateEffect", "IsCasterCommandCenterOrPlanetaryFortress"}});
            }
            s.cargo_ability.clear();
        }
        s.loaded = u.loaded;
    }
}

void ActorDriver::cooldown_edges(const sim::Unit& u, Shadow& s, ActorInstance& a, bool sim_ticked) {
    static const bool kCooldownOld = std::getenv("OMC_ABIL_COOLDOWN_ANIM_OLD") != nullptr;
    if (!kCooldownOld && sim_ticked && cooldown_ability && (!u.ability_cd.empty() || !s.cooldown_live.empty())) {
        std::vector<std::string> now;
        for (const auto& e : u.ability_cd) {
            if (e.second.raw() <= 0) continue;
            const std::string name = cooldown_ability(u, int(e.first));
            if (!name.empty()) now.push_back(name);
        }
        for (const std::string& n : now)
            if (std::find(s.cooldown_live.begin(), s.cooldown_live.end(), n) == s.cooldown_live.end())
                a.raise("AbilCooldown", n, "Spend");
        for (const std::string& n : s.cooldown_live)
            if (std::find(now.begin(), now.end(), n) == now.end()) a.raise("AbilCooldown", n, "Regen");
        s.cooldown_live = std::move(now);
    }
}

void ActorDriver::observe(const sim::World& world, float dt_ms, bool sim_ticked) {
    const std::vector<sim::Unit>& units = world.units();
    if (shadows.size() < units.size()) shadows.resize(units.size());
    if (actors.size() < units.size()) actors.resize(units.size());

    observe_upgrades(world);

    for (size_t i = 0; i < units.size(); ++i) {
        const sim::Unit& u = units[i];
        Shadow& s = shadows[i];
        ActorInstance& a = actors[i];

        if (s.known && !u.alive && !s.alive) {
            constexpr float kParkAfterMs = 10000.0f;
            s.dead_ms += dt_ms;
            if (s.dead_ms >= kParkAfterMs && a.queued.empty() && a.timers.empty() && a.tint_left_ms <= 0.0f && a.last_events.empty() &&
                u.x == s.x && u.y == s.y && u.constructing == s.constructing && s.burrow_finish_ms < 0.0f && s.depot_finish_ms < 0.0f) {
                s.parked_ms += dt_ms;
                continue;
            }
        }
        if (s.parked_ms > 0.0f) {
            a.advance(s.parked_ms);
            s.parked_ms = 0.0f;
            s.dead_ms = 0.0f;
        }

        if (!s.known) {
            first_sight(world, u, s, a);
        }
        if (u.id < models.size() && models[u.id] && models[u.id] != late_model() && models[u.id] != a.model) {
            const bool first_model = !a.model;
            a.model = models[u.id];
            for (int& c : a.cached_seq) c = -2;
            for (AnimSlot& sl : a.slots)
                sl.sequence = select_sequence(*a.model, sl.props, a.seed);
            if (first_model) a.late_clips();
            static const bool kBlendFromOldSwap = std::getenv("OMC_ANIM_BLEND_FROM_OLD") != nullptr;
            if (!kBlendFromOldSwap) a.reset_blend();
        }

        if (sim_ticked) {
            if (s.alive && !u.alive) a.trigger(AnimState::Death);
            if (s.alive && !u.alive && !s.destroyed_raised) {
                a.raise("UnitDeath", u.catalog_id, std::string());
                a.raise("ActorDestruction", u.catalog_id, std::string());
                s.destroyed_raised = true;
            }
            if (u.constructing != s.constructing) {
                if (u.constructing)
                    a.raise("UnitConstruction", u.catalog_id, "Start");
                else
                    a.raise("UnitConstruction", u.catalog_id, u.alive ? "Finish" : "Cancel");
                s.constructing = u.constructing;
            }

            if (u.cooldown > s.cooldown && s.cooldown == sim::Fixed::from_int(0) && u.alive)
                a.trigger(AnimState::Attack);

            if (u.cast_count != s.cast_count && u.alive) a.trigger(AnimState::Cast);

            if (u.alive && u.flying != s.flying) {
                a.trigger(u.flying ? AnimState::FlyStart : AnimState::FlyEnd);
                if (!unit_height_old()) a.raise("UnitHeightUpdate", u.catalog_id, u.flying ? "Lift" : "Land");
            }
            if (u.alive && !u.flying && s.flying && u.speed.raw() == 0 &&
                u.id < spawn_facing_set.size() && spawn_facing_set[u.id]) {
                a.facing = spawn_facing[u.id];
                a.facing_known = true;
            }

            burrow_edge(u, s, a);

            if (burrow_finish_old() && s.burrow_finish_ms >= 0.0f && burrow_pair && !u.catalog_id.empty()) {
                s.burrow_finish_ms -= dt_ms;
                if (s.burrow_finish_ms <= 0.0f) finish_burrow(u, s, a);
            }

            depot_edge(u, s, a, dt_ms);

            bool moving = (u.x != s.x || u.y != s.y);
            if (moving != s.moving) {
                a.raise("UnitMovementUpdate", u.catalog_id, moving ? "Walk" : "Stand");
                s.moving = moving;
            }
            resource_edges(u, s, a);
            look_targets(world, u, a);
            static const bool kChargeAnimOld = std::getenv("OMC_ABIL_CHARGE_ANIM_OLD") != nullptr;
            if (!kChargeAnimOld && u.alive && u.build_charges >= 0 && !a.event_rules.empty()) {
                if (s.build_charges >= 0 && u.build_charges != s.build_charges) {
                    const char* edge = u.build_charges < s.build_charges ? "Spend" : "Regen";
                    for (const ActorEventRule& rr : a.event_rules)
                        if (rr.head == "AbilCharge" && rr.sub == edge) {
                            const std::string subject = rr.subject;
                            a.raise("AbilCharge", subject, edge);
                            break;
                        }
                }
                s.build_charges = u.build_charges;
            }
            if (u.cooldown > s.cooldown && s.cooldown == sim::Fixed::from_int(0) && u.alive) {
                weapon_start(world, u, s, a);
            }
            static const bool kWeaponStopOld = std::getenv("OMC_WEAPON_STOP_OLD") != nullptr;
            if (!kWeaponStopOld) {
                const bool attacking_now = u.alive && u.target != sim::kNoTarget;
                if (s.attacking && !attacking_now && !s.last_weapon.empty()) a.raise("WeaponStop", s.last_weapon, "AttackStop");
                s.attacking = attacking_now;
            }
            if (u.flying)
                a.set_air_activity(moving);
            else {
                const bool gathering_now = u.mine_cd.raw() > 0;
                a.set_activity(moving, gathering_now);
                if (!a.harvest_abil.empty() && gathering_now != s.gathering) {
                    a.raise("Abil", a.harvest_abil, gathering_now ? "Start" : "Stop");
                    s.gathering = gathering_now;
                }
            }
            morph_edges(world, u, s, a);

            const double authored_walk =
                a.walk_anim_bus > 0.0f ? double(a.walk_anim_bus)
                : a.rules && a.rules->walk_anim_move_speed > 0.0 ? a.rules->walk_anim_move_speed : 0.0;
            float authored = float(authored_walk > 0.0 ? authored_walk : u.speed.to_double());
            float actual = float(u.speed.to_double());
            if (authored > 0.0f) {
                if (world.creep().is_creep(u.x, u.y))
                    actual *= float(u.speed_mult_creep.to_double());
                for (const sim::BehaviorInstance& b : u.behaviors)
                    actual *= float(b.speed_mult.to_double());
            }
            a.walk_scale = walk_time_scale(authored, actual, u.flying);
            heading(world, u, s, a);

            s.alive = u.alive;
            s.x = u.x; s.y = u.y; s.cooldown = u.cooldown; s.cast_count = u.cast_count;
            s.flying = u.flying;
            s.burrowed = burrow_state(u);
        }

        if (!burrow_finish_old() && s.burrow_finish_ms >= 0.0f && burrow_pair && !u.catalog_id.empty()) {
            if (s.burrow_sim_timed) {
                if (sim_ticked && u.burrow_timer.raw() <= 0) finish_burrow(u, s, a);
            } else {
                s.burrow_finish_ms -= dt_ms;
                if (s.burrow_finish_ms <= 0.0f) finish_burrow(u, s, a);
            }
        }

        fidget(u, s, a, dt_ms);
        cargo_edge(world, u, s, a, sim_ticked);
        cooldown_edges(u, s, a, sim_ticked);

        if (const std::string& shown = s.catalog_id.empty() ? u.catalog_id : s.catalog_id; catalog && a.model_link_for != shown) {
            a.model_link_for = shown;
            a.model_link = model_link_of(*catalog, shown);
        }
        a.advance(dt_ms);
        a.raise_model_events();
        a.pump(dt_ms);
        trace_drops(u.catalog_id, a.dropped_verbs);
        a.fit_next_ms = 0.0f;
        if (audio && !a.last_events.empty())
            emit_event_cues(*audio, a.last_events, u.id);
    }
}

}
