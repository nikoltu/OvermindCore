#include "omc/core/env_once.hpp"
#include <algorithm>
#include <cstdlib>
#include "omc/render/actor.hpp"

#include <cmath>
#include <cstdio>
#include <set>

#include "omc/data/catalog.hpp"
#include "omc/render/actor_rules.hpp"
#include "omc/render/actor_support.hpp"
#include "omc/render/anim_select.hpp"
#include "omc/render/audio_sink.hpp"
#include "omc/render/frame_prof.hpp"
#include "omc/render/quality.hpp"

namespace omc::render {

static bool burrow_state(const sim::Unit& u) { return u.burrow_timer.raw() > 0 ? u.burrow_to : u.burrowed; }
static bool depot_state(const sim::Unit& u) { return u.depot_timer.raw() > 0 ? u.depot_to : u.lowered; }

namespace {
const std::vector<std::string>& tokens_for(AnimState s) {
    static const std::vector<std::string> birth{"Birth"}, stand{"Stand"}, walk{"Walk"},
        attack{"Attack"}, death{"Death"},
        gather{"Work", "Stand Gather", "Gather"},
        cast{"Spell", "Spell Channel", "Channel"},
        fly_start{"Fly", "Start"}, fly_stand{"Fly", "Stand"},
        fly_walk{"Fly", "Walk"}, fly_end{"Fly", "End"};
    switch (s) {
        case AnimState::Birth: return birth;
        case AnimState::Walk: return walk;
        case AnimState::Attack: return attack;
        case AnimState::Death: return death;
        case AnimState::Gather: return gather;
        case AnimState::Cast: return cast;
        case AnimState::FlyStart: return fly_start;
        case AnimState::FlyStand: return fly_stand;
        case AnimState::FlyWalk: return fly_walk;
        case AnimState::FlyEnd: return fly_end;
        case AnimState::Stand: default: return stand;
    }
}
float clip_len(const formats::Model& m, int seq) {
    if (seq < 0 || seq >= int(m.sequences.size())) return 0;
    float l = float(m.sequences[seq].length_ms());
    return l > 1 ? l : 1000.0f;
}
}

const std::vector<std::string>& ActorInstance::tokens_of(AnimState s) const {
    if (rules && rules->valid && !rules->tokens(s).empty()) return rules->tokens(s);
    return tokens_for(s);
}

int ActorInstance::sequence_of(AnimState s) {
    int i = int(s);
    if (cached_seq[i] == -2) {
        int r = -1;
        if (model) {
            const std::vector<std::string>& base = tokens_of(s);
            if (s == AnimState::Attack)
                r = select_sequence(*model, swing_tokens(base, swing), seed);
            if (r < 0 && !anim_groups.empty()) {
                std::vector<std::string> grouped = base;
                grouped.insert(grouped.end(), anim_groups.begin(), anim_groups.end());
                r = select_sequence(*model, grouped, seed);
            }
            if (r < 0) r = select_sequence(*model, base, seed);
            static const bool kFlyWalkOld = std::getenv("OMC_FLY_WALK_FALLBACK_OLD") != nullptr;
            if (r < 0 && !kFlyWalkOld && s == AnimState::FlyWalk) r = select_sequence(*model, tokens_of(AnimState::Walk), seed);
            if (r < 0 && (s == AnimState::FlyStart || s == AnimState::FlyWalk ||
                          s == AnimState::FlyEnd))
                r = select_sequence(*model, tokens_of(AnimState::FlyStand), seed);
        }
        if (r < 0 && model)
            r = select_sequence(*model, tokens_of(AnimState::Stand), seed);
        if (r < 0 && model && !model->sequences.empty()) r = 0;
        if (r >= 0 && model && idle_loops > 0 && (s == AnimState::Stand || s == AnimState::FlyStand)) r = select_take(*model, r, seed, idle_loops);
        if (r >= 0 && model && walk_loops > 0 && (s == AnimState::Walk || s == AnimState::FlyWalk)) r = select_take(*model, r, seed, walk_loops);
        static const bool kOneshotTakes = std::getenv("OMC_NO_ONESHOT_TAKES") == nullptr;
        if (kOneshotTakes && r >= 0 && model && oneshot_plays > 0 && (s == AnimState::Attack || s == AnimState::Death || s == AnimState::Cast))
            r = select_take(*model, r, seed, oneshot_plays);
        cached_seq[i] = r;
    }
    return cached_seq[i];
}

namespace {

bool trigger_field_matches(const std::string& authored, const std::string& actual) {
    return authored.empty() || authored == "*" || authored == actual;
}

bool compare_term(const std::string& authored, const std::string& actual) {
    const std::size_t sp = authored.find(' ');
    if (sp == std::string::npos) return false;
    const std::string op = authored.substr(0, sp);
    const double want = std::atof(authored.c_str() + sp + 1);
    const double have = std::atof(actual.c_str());
    if (op == "GE") return have >= want;
    if (op == "GT") return have > want;
    if (op == "LE") return have <= want;
    if (op == "LT") return have < want;
    if (op == "EQ") return have == want;
    if (op == "NE") return have != want;
    return false;
}

bool filters_match(const ActorEventRule& r, const ActorEvent& ev, std::size_t* unanswerable,
                   const std::map<std::string, int>* status, const ActorInstance* self = nullptr) {
    static const bool kUnitFiltersOld = std::getenv("OMC_UNIT_RULE_FILTERS_OLD") != nullptr;
    static const bool kElevationOld = std::getenv("OMC_ATTACK_ELEVATION_OLD") != nullptr;
    for (const auto& f : r.filters) {
        const bool negated = !f.first.empty() && f.first[0] == '!';
        const std::string fkey = negated ? f.first.substr(1) : f.first;
        if (!kElevationOld && (fkey == "WeaponTargetElevation" || fkey == "WeaponTargetDistance")) {
            const std::string* have = nullptr;
            for (const auto& c : ev.ctx)
                if (c.first == fkey) have = &c.second;
            if (!have) {
                if (unanswerable) ++*unanswerable;
                return false;
            }
            if (compare_term(f.second, *have) == negated) return false;
            continue;
        }
        if (!kUnitFiltersOld && self && !self->host_owned && fkey == "AnimPlaying") {
            if (self->anim_playing(f.second) == negated) return false;
            continue;
        }
        if (!kUnitFiltersOld && self && !self->host_owned && fkey == "UnitWalking") {
            const bool walking = self->baseline == AnimState::Walk || self->baseline == AnimState::FlyWalk;
            if (walking == negated) return false;
            continue;
        }
        if (status && (fkey == "HasStatus" || fkey == "IsStatus")) {
            std::string name = f.second;
            int want = 0;
            bool truth;
            if (fkey == "IsStatus") {
                const std::size_t sp = f.second.find(' ');
                name = f.second.substr(0, sp);
                want = sp == std::string::npos ? 0 : std::atoi(f.second.c_str() + sp + 1);
            }
            const auto it = status->find(name);
            const int have = it == status->end() ? 0 : it->second;
            truth = fkey == "HasStatus" ? have > 0 : have == want;
            if (truth == negated) return false;
            continue;
        }
        if (!quality_terms_old() && (fkey == "Option" || fkey == "ModelIsLowQuality")) {
            const int q = quality_term(render_quality(), fkey, f.second);
            if (q >= 0) {
                if ((q == 1) == negated) return false;
                continue;
            }
        }
        if (fkey == "Option" && f.second.rfind("Effects ", 0) == 0) {
            const bool truth = f.second.substr(8) == "Ultra";
            if (truth == negated) return false;
            continue;
        }
        if (!negated) {
            bool ok = false;
            for (const auto& c : ev.ctx)
                if (c.first == f.first && c.second == f.second) { ok = true; break; }
            if (!ok) return false;
            continue;
        }
        const std::string key = f.first.substr(1);
        bool carried = false, same = false;
        for (const auto& c : ev.ctx)
            if (c.first == key) {
                carried = true;
                same = c.second == f.second;
                break;
            }
        if (!carried) {
            if (unanswerable) ++*unanswerable;
            return false;
        }
        if (same) return false;
    }
    return true;
}

float timer_delay_ms(const std::string& arg) {
    const std::size_t comma = arg.find(',');
    const std::string hi = comma == std::string::npos ? arg : arg.substr(comma + 1);
    return float(std::atof(hi.c_str()) * 1000.0);
}

}

void ActorInstance::bind_event_rules(std::vector<ActorEventRule> rules) {
    event_rules = std::move(rules);
    std::vector<int> ladder;
    for (const ActorEventRule& r : event_rules)
        for (const auto& f : r.filters) {
            const std::string k = (!f.first.empty() && f.first[0] == '!') ? f.first.substr(1) : f.first;
            if (k != "ModelVariation") continue;
            ladder.push_back(std::atoi(f.second.c_str()));
        }
    std::sort(ladder.begin(), ladder.end());
    ladder.erase(std::unique(ladder.begin(), ladder.end()), ladder.end());
    model_variation = ladder.empty() ? -1 : ladder[seed % ladder.size()];
    if (model_variation >= 0) frame_prof_count("modelvar.bound", 1.0);
}

int ActorInstance::apply_birth_groups(const std::string& unit_id) {
    if (unit_id.empty() || OMC_ENV_ONCE("OMC_NO_BIRTH_GROUPS")) return 0;
    int n = 0;
    static const bool kBirthForever = std::getenv("OMC_NO_BIRTH_FOREVER_CLIPS") == nullptr;
    if (const char* bt = OMC_ENV_ONCE("OMC_BIRTH_TRACE"); bt && unit_id == bt) {
        std::fprintf(stderr, "[birth] %s: %zu rules bound\n", unit_id.c_str(), event_rules.size());
        for (const ActorEventRule& r : event_rules)
            if (r.head.find("Birth") != std::string::npos || r.verb == "AnimPlay") {
                std::string al;
                for (const std::string& a : r.args) al += " [" + a + "]";
                std::fprintf(stderr, "[birth]   head '%s' subject '%s' sub '%s' filters %zu verb %s%s\n", r.head.c_str(), r.subject.c_str(), r.sub.c_str(), r.filters.size(), r.verb.c_str(), al.c_str());
            }
    }
    if (kBirthForever)
        for (const ActorEventRule& r : event_rules) {
            if (r.head != "UnitBirth" || !(r.subject.empty() || r.subject == unit_id) || !r.sub.empty() || !r.filters.empty()) continue;
            if (r.verb != "AnimPlay" || r.args.size() < 3 || r.args[0].empty()) continue;
            if (std::find(r.args.begin() + 2, r.args.end(), "PlayForever") == r.args.end()) continue;
            if (std::find(birth_clips.begin(), birth_clips.end(), r.args[0]) != birth_clips.end()) continue;
            birth_clips.push_back(r.args[0]);
            const AnimArgs a2 = anim_args_of(r.args);
            anim_play(r.args[0], a2.props, true,   1);
            ++n;
        }
    for (const ActorEventRule& r : event_rules) {
        if (r.head != "UnitBirth" || r.subject != unit_id || !r.sub.empty() || !r.filters.empty()) continue;
        if (r.verb != "AnimGroupApply" || r.args.empty() || r.args[0].empty()) continue;
        const bool bare = r.args.size() == 1 || (r.args.size() >= 3 && r.args[1] == "{}" && r.args[2] == "{}");
        if (!bare || std::find(anim_groups.begin(), anim_groups.end(), r.args[0]) != anim_groups.end()) continue;
        anim_groups.push_back(r.args[0]);
        for (int& c : cached_seq) c = -2;
        ++n;
    }
    return n;
}

void ActorInstance::raise(const std::string& head, const std::string& subject,
                          const std::string& sub,
                          std::vector<std::pair<std::string, std::string>> ctx) {
    if (event_rules.empty()) return;
    if (model_variation >= 0) {
        bool carried = false;
        for (const auto& c : ctx)
            if (c.first == "ModelVariation") { carried = true; break; }
        if (!carried) ctx.emplace_back("ModelVariation", std::to_string(model_variation));
        frame_prof_count("modelvar.answered", 1.0);
    }
    ActorEvent ev;
    ev.head = head;
    ev.subject = subject;
    ev.sub = sub;
    ev.ctx = std::move(ctx);
    queued.push_back(std::move(ev));
}

bool ActorInstance::has_child(const std::string& name) const {
    for (const ActorChild& c : children)
        if (c.name == name) return true;
    return false;
}

bool ActorInstance::timer_armed(const std::string& name) const {
    for (const ActorTimer& t : timers)
        if (t.name == name) return true;
    return false;
}

void ActorInstance::retarget_tint(float blend_ms) {
    for (int k = 0; k < 3; ++k) {
        tint_from[k] = bus_tint_set ? bus_tint[k] : 1.0f;
        tint_to[k] = tint_layers.empty() ? 1.0f : tint_layers.back().rgb[k];
    }
    tint_blend_ms = blend_ms > 0.0f ? blend_ms : 0.0f;
    tint_left_ms = tint_blend_ms;
    advance_tint(0.0f);
}

void ActorInstance::advance_tint(float dt_ms) {
    if (tint_left_ms > 0.0f) tint_left_ms = std::max(0.0f, tint_left_ms - dt_ms);
    const float f = tint_blend_ms > 0.0f ? 1.0f - tint_left_ms / tint_blend_ms : 1.0f;
    for (int k = 0; k < 3; ++k) bus_tint[k] = tint_from[k] + (tint_to[k] - tint_from[k]) * f;
    bus_tint_set = !tint_layers.empty() || tint_left_ms > 0.0f;
}

void ActorInstance::send(const std::string& verb, const std::vector<std::string>& args) {
    std::vector<ActorEventRule> kept_rules = std::move(event_rules);
    std::vector<ActorEvent> kept_queue = std::move(queued);
    const int kept_route = route_sends;
    ActorEventRule r;
    r.head = "Send";
    r.verb = verb;
    r.args = args;
    event_rules.clear();
    event_rules.push_back(std::move(r));
    queued.clear();
    route_sends = 0;
    raise("Send");
    pump(0.0f);
    route_sends = kept_route;
    event_rules = std::move(kept_rules);
    std::vector<ActorEvent> raised = std::move(queued);
    queued = std::move(kept_queue);
    queued.insert(queued.end(), raised.begin(), raised.end());
}

std::vector<LookAtDef> lookat_defs_for(const data::Catalog& cat, const std::vector<ActorEventRule>& rules) {
    static std::map<const void*, std::map<std::string, LookAtDef>> defs_by_cat;
    static std::map<const void*, std::map<std::string, std::vector<std::string>>> alias_by_cat;
    std::map<std::string, LookAtDef>& defs = defs_by_cat[&cat];
    std::map<std::string, std::vector<std::string>>& by_alias = alias_by_cat[&cat];
    if (defs.empty()) {
        for (const std::string& lid : cat.ids("CActorLookAt")) {
            LookAtDef d;
            d.id = lid;
            const std::string type = cat.scalar("CActorLookAt", lid, "Type").value_or("");
            for (const core::XmlNode& n : cat.resolved("CActorLookAt", lid)) {
                if (n.name == "Aliases") {
                    if (const std::string* v = n.attr("value")) {
                        d.aliases.push_back(*v);
                        by_alias[*v].push_back(lid);
                    }
                } else if (n.name == "Types" && !type.empty() && n.attr_or("Id", "") == type) {
                    for (const core::XmlNode& c : n.children) {
                        if (c.name == "Start") {
                            d.group = c.attr_or("Group", d.group);
                            d.weight = float(std::atof(c.attr_or("Weight", "1").c_str()));
                            d.start_ms = float(std::atof(c.attr_or("Time", "0").c_str()));
                        } else if (c.name == "Stop") {
                            d.stop_ms = float(std::atof(c.attr_or("Time", "0").c_str()));
                        }
                    }
                }
            }
            defs[lid] = std::move(d);
        }
    }
    std::vector<LookAtDef> out;
    std::set<std::string> seen;
    const auto take = [&](const std::string& name) {
        std::vector<std::string> ids;
        if (defs.count(name)) ids.push_back(name);
        if (auto al = by_alias.find(name); al != by_alias.end()) ids.insert(ids.end(), al->second.begin(), al->second.end());
        for (const std::string& lid : ids)
            if (seen.insert(lid).second && !defs[lid].group.empty()) out.push_back(defs[lid]);
    };
    for (const ActorEventRule& r : rules) {
        if (r.verb.rfind("LookAt", 0) == 0 && !r.target.empty()) take(r.target);
        if (r.verb == "Create" && r.args.size() == 1) take(r.args[0]);
    }
    return out;
}

void ActorInstance::lookat_verb(const std::string& target, const std::string& verb) {
    for (LookAtState& ls : lookats) {
        bool hit = ls.def.id == target;
        for (const std::string& al : ls.def.aliases)
            if (al == target) hit = true;
        if (!hit) continue;
        ls.engaged = verb == "LookAtEngage";
        if (verb == "LookAtStop") ls.level = 0.0f;
    }
}

void ActorInstance::advance_lookats(float dt_ms) {
    for (LookAtState& ls : lookats) {
        const float full = ls.def.weight;
        if (ls.engaged) {
            ls.level = ls.def.start_ms > 0.0f ? std::min(full, ls.level + full * dt_ms / ls.def.start_ms) : full;
        } else {
            ls.level = ls.def.stop_ms > 0.0f ? std::max(0.0f, ls.level - full * dt_ms / ls.def.stop_ms) : 0.0f;
        }
    }
}

static bool opacity_verb(const std::string& verb) {
    return verb == "SetOpacity" || verb == "ClearOpacity" || verb == "SetVisibility";
}

static bool shows(const ActorEventRule& r) {
    if (r.verb == "ClearOpacity") return true;
    return !r.args.empty() && std::atof(r.args[0].c_str()) > 0.0;
}

static bool can_fire(const ActorEventRule& r) {
    if (!actor_head_raised(r.head)) return false;
    for (const auto& f : r.filters) {
        const bool negated = !f.first.empty() && f.first[0] == '!';
        const std::string key = negated ? f.first.substr(1) : f.first;
        if (key == "Option" || key == "ModelIsLowQuality") {
            if (key == "Option" && f.second.rfind("Effects ", 0) == 0) continue;
            if (quality_terms_old() || quality_term(render_quality(), key, f.second) < 0) return false;
        } else if (!actor_filter_carried(r.head, key, negated)) {
            return false;
        }
    }
    return true;
}

bool ActorInstance::hides_for_good(const ActorEventRule& r) const {
    if (!opacity_verb(r.verb) || shows(r)) return false;
    bool shown_again = false;
    for (const ActorEventRule& o : event_rules) {
        if (o.target != r.target || !opacity_verb(o.verb) || !shows(o)) continue;
        if ((o.verb == "SetVisibility") != (r.verb == "SetVisibility")) continue;
        if (can_fire(o)) return false;
        shown_again = true;
    }
    return shown_again;
}

void ActorInstance::forward_look(const std::string& verb, const std::vector<std::string>& args) {
    constexpr std::size_t kMaxLookSends = 16;
    if (look_sends.size() >= kMaxLookSends) look_sends.erase(look_sends.begin());
    look_sends.emplace_back(verb, args);
    look_touched = true;
}

void ActorInstance::drop_verb(const ActorEventRule& r) {
    ++unhandled_verbs;
    ++dropped_verbs[r.verb];
}

void ActorInstance::advance_opacity(float dt_ms) {
    if (opacity_left_ms <= 0.0f) return;
    opacity_left_ms = std::max(0.0f, opacity_left_ms - dt_ms);
    const float f = opacity_blend_ms > 0.0f ? 1.0f - opacity_left_ms / opacity_blend_ms : 1.0f;
    bus_opacity = opacity_from + (opacity_to - opacity_from) * f;
}

void ActorInstance::pump(float dt_ms) {
    if (tint_left_ms > 0.0f) advance_tint(dt_ms);
    advance_opacity(dt_ms);
    for (ActorChild& ch : children)
        if (ch.look_sent && ch.rig) ch.rig->advance_opacity(dt_ms);
    if (event_rules.empty()) return;

    for (std::size_t i = 0; i < timers.size();) {
        timers[i].left_ms -= dt_ms;
        if (timers[i].left_ms <= 0.0f) {
            const std::string name = timers[i].name;
            timers.erase(timers.begin() + long(i));
            raise("TimerExpired", std::string(), std::string(), {{"TimerName", name}});
        } else {
            ++i;
        }
    }

    constexpr std::size_t kMaxDispatchPerTick = 64;
    std::size_t done = 0;
    for (std::size_t qi = 0; qi < queued.size(); ++qi) {
        if (done >= kMaxDispatchPerTick) {
            bus_overflow += queued.size() - qi;
            break;
        }
        const ActorEvent ev = queued[qi];
        bool exact_sub = false;
        for (const auto& c : ev.ctx)
            if (c.first == "ExactSub") exact_sub = true;
        std::set<std::string> bracket_started;
        static const bool kBracketFirstOld = std::getenv("OMC_ATTACK_ELEVATION_OLD") != nullptr;
        for (const ActorEventRule& r : event_rules) {
            if (exact_sub && r.sub != ev.sub) continue;
            if (!trigger_field_matches(r.head, ev.head)) continue;
            if (!trigger_field_matches(r.subject, ev.subject)) continue;
            if (!trigger_field_matches(r.sub, ev.sub)) continue;
            if (!filters_match(r, ev, &unanswerable_filters, &status, this)) continue;
            if ((r.verb == "LookAtEngage" || r.verb == "LookAtDisengage" || r.verb == "LookAtStop") && !r.target.empty() &&
                OMC_ENV_ONCE("OMC_LOOKAT_OLD") == nullptr) {
                lookat_verb(r.target, r.verb);
                ++done;
                ++rules_fired;
                continue;
            }
            if (route_sends > 0) {
                const bool material = r.verb.rfind("ModelMaterial", 0) == 0;
                const bool aimed = !r.target.empty() && r.target != "::Self" && r.target != "::Main";
                const bool unit_side = route_sends > 1 && ((r.verb == "Create" && !r.args.empty()) || r.verb.rfind("Anim", 0) == 0);
                if (material || aimed || unit_side) {
                    outbox.push_back(r);
                    ++done;
                    continue;
                }
            }
            static const bool kBlendVerbOld = std::getenv("OMC_ANIM_BLEND_VERB_OLD") != nullptr;
            if (!kBlendVerbOld && r.target.empty() && r.verb == "AnimBlendTimeApply") {
                const float v = r.args.empty() ? -1.0f : float(std::atof(r.args[0].c_str())) * 1000.0f;
                bus_blend_ms = r.args.empty() ? -1.0f : (v > 0.0f ? v : 0.0f);
                ++done;
                continue;
            }
            if (!kBlendVerbOld && r.target.empty() && r.verb.rfind("Anim", 0) == 0) latched_blend_ms = bus_blend_ms;
            static const bool kTargetOnHost = std::getenv("OMC_ACTOR_TARGET_ON_HOST") != nullptr;
            if (!kTargetOnHost && !r.target.empty() && r.target != "::Host" && r.target != "::Self" && r.target != "::Main") {
                static const bool kChildLookOld = std::getenv("OMC_CHILD_LOOK_VERBS_OLD") != nullptr;
                bool taken = false;
                for (std::size_t ci = 0; ci < children.size(); ++ci) {
                    if (children[ci].name != r.target) continue;
                    taken = true;
                    if (r.verb == "Destroy" && r.args.empty()) {
                        children.erase(children.begin() + long(ci));
                    } else if (r.verb == "AnimPlay" && r.args.size() >= 2 && children[ci].rig) {
                        const AnimArgs ta = anim_args_of(r.args);
                        children[ci].rig->anim_play(r.args[0], ta.props, ta.looping, 2);
                    } else if (r.verb.rfind("Anim", 0) == 0 && OMC_ENV_ONCE("OMC_MODEL_ADDITION_OLD") == nullptr) {
                        if (children[ci].rig)
                            children[ci].rig->send(r.verb, r.args);
                        else
                            children[ci].pending.emplace_back(r.verb, r.args);
                    } else if (!kChildLookOld && opacity_verb(r.verb) && !hides_for_good(r) &&
                               (!children[ci].rig || children[ci].rig->host_owned)) {
                        ActorChild& ch = children[ci];
                        ch.look_sent = true;
                        if (ch.rig) {
                            ch.rig->send(r.verb, r.args);
                        } else {
                            ch.pending.erase(std::remove_if(ch.pending.begin(), ch.pending.end(),
                                                            [&](const auto& pm) { return pm.first == r.verb; }),
                                             ch.pending.end());
                            ch.pending.emplace_back(r.verb, r.args);
                        }
                    } else {
                        taken = false;
                    }
                    break;
                }
                if (!taken) ++dropped_verbs[r.verb + " -> " + r.target];
                ++done;
                continue;
            }
            ++done;
            ++rules_fired;
            if (OMC_ENV_ONCE("OMC_BUS_TRACE")) {
                std::fprintf(stderr, "[bus] %s.%s.%s -> %s", ev.head.c_str(), ev.subject.c_str(), ev.sub.c_str(), r.verb.c_str());
                for (const std::string& a : r.args) std::fprintf(stderr, " %s", a.c_str());
                std::fprintf(stderr, " | slots before:");
                for (const AnimSlot& sl : slots) std::fprintf(stderr, " %s(seq %d%s)", sl.name.c_str(), sl.sequence, sl.closing_phase ? " closing" : "");
                std::fprintf(stderr, "\n");
            }
            if (r.verb == "TimerSet" && r.args.size() >= 2) {
                const std::string& name = r.args[1];
                for (std::size_t t = 0; t < timers.size(); ++t)
                    if (timers[t].name == name) { timers.erase(timers.begin() + long(t)); break; }
                ActorTimer nt;
                nt.name = name;
                nt.left_ms = timer_delay_ms(r.args[0]);
                timers.push_back(nt);
            } else if (r.verb == "TimerKill" && !r.args.empty()) {
                for (std::size_t t = 0; t < timers.size(); ++t)
                    if (timers[t].name == r.args[0]) {
                        timers.erase(timers.begin() + long(t));
                        break;
                    }
            } else if (r.verb == "AnimPlay" && r.args.size() >= 2) {
                const AnimArgs a2 = anim_args_of(r.args);
                anim_play(r.args[0], a2.props, a2.looping,   1);
                fit_slot_to_event(r.args[0], ev);
                if (!a2.loop_flagged && model)
                    for (AnimSlot& sl : slots)
                        if (sl.name == r.args[0] && sl.sequence >= 0 && std::size_t(sl.sequence) < model->sequences.size()) {
                            sl.looping = false;
                            sl.clip_once = true;
                        }
                static const bool kBirthReplayOld = std::getenv("OMC_BIRTH_SLOT_REPLAY_OLD") != nullptr;
                if (!kBirthReplayOld && model && has_oneshot && oneshot == AnimState::Birth && ev.head == "UnitBirth") {
                    const int bseq = sequence_of(AnimState::Birth);
                    for (const AnimSlot& sl : slots)
                        if (sl.name == r.args[0] && bseq >= 0 && sl.sequence == bseq) {
                            has_oneshot = false;
                            clock = 0.0f;
                            break;
                        }
                }
            } else if (r.verb == "AnimBaselineStop" || r.verb == "AnimBaselineStart") {
                baseline_stopped = r.verb == "AnimBaselineStop";
            } else if (r.verb == "AnimClear" && !r.args.empty()) {
                anim_clear(r.args[0]);
            } else if (r.verb == "AnimGroupApply" || r.verb == "AnimBracketStart") {
                static const bool kBracesEmpty = std::getenv("OMC_ANIM_GROUP_BRACES_AS_CLIP") == nullptr;
                const bool bare_group = kBracesEmpty && r.verb == "AnimGroupApply" && r.args.size() >= 3 && !r.args[0].empty() &&
                                        r.args[1] == "{}" && r.args[2] == "{}";
                if (r.args.size() < 2 || bare_group) {
                    if (r.verb == "AnimGroupApply" && (r.args.size() == 1 || bare_group) && !r.args[0].empty()) {
                        if (std::find(anim_groups.begin(), anim_groups.end(), r.args[0]) == anim_groups.end()) {
                            anim_groups.push_back(r.args[0]);
                            for (int& c : cached_seq) c = -2;
                        }
                        continue;
                    }
                    drop_verb(r);
                    continue;
                }
                auto split = [](const std::string& in) {
                    std::vector<std::string> out;
                    std::string tok;
                    for (char c : in) {
                        if (c == ',') {
                            if (!tok.empty()) out.push_back(tok);
                            tok.clear();
                        } else {
                            tok.push_back(c);
                        }
                    }
                    if (!tok.empty()) out.push_back(tok);
                    return out;
                };
                const std::string slot_name = r.args[0];
                if (!kBracketFirstOld && ev.head == "WeaponStart" && r.verb == "AnimBracketStart" && !bracket_started.insert(slot_name).second) continue;
                const std::vector<std::string> opening = split(r.args[1]);
                std::vector<std::string> closing;
                if (r.verb == "AnimGroupApply") {
                    if (r.args.size() >= 3) closing = split(r.args[2]);
                } else if (r.args.size() >= 4) {
                    closing = split(r.args[3]);
                }
                std::vector<std::string> content;
                if (r.verb == "AnimBracketStart" && r.args.size() >= 3 && r.args[2] != "IGNORE")
                    content = split(r.args[2]);
                anim_play(slot_name, opening,   false,   1);
                if (r.verb == "AnimGroupApply") fit_slot_to_event(slot_name, ev);
                static const bool kInstantOld = std::getenv("OMC_BURROW_FIRST_EDGE_OLD") != nullptr;
                bool morph_edge = false;
                for (const auto& kv : ev.ctx) if (kv.first == "MorphEdge") morph_edge = true;
                if (!kInstantOld && !morph_edge && r.verb == "AnimGroupApply" && model)
                    for (std::size_t ai = 3; ai < r.args.size(); ++ai)
                        for (const std::string& fl : split(r.args[ai]))
                            if (fl == "Instant")
                                for (AnimSlot& sl : slots)
                                    if (sl.name == slot_name && sl.sequence >= 0 && std::size_t(sl.sequence) < model->sequences.size())
                                        sl.time_ms = float(model->sequences[std::size_t(sl.sequence)].length_ms());
                float open_rate = 1.0f, all_rate = 1.0f;
                if (host_owned && r.verb == "AnimBracketStart" && model && r.args.size() >= 7) {
                    const std::string& kind = r.args[6];
                    const float t = float(std::atof(r.args[5].c_str()));
                    if (t > 0.0f && kind == "AsTimeScale") {
                        open_rate = all_rate = t;
                    } else if (t > 0.0f && kind == "AsDuration") {
                        for (const AnimSlot& sl : slots)
                            if (sl.name == slot_name && sl.sequence >= 0 && std::size_t(sl.sequence) < model->sequences.size()) {
                                const float len = float(model->sequences[std::size_t(sl.sequence)].length_ms());
                                if (len > 0.0f) open_rate = len / (t * 1000.0f);
                            }
                    }
                }
                bool once = false;
                if (host_owned && r.verb == "AnimBracketStart")
                    for (std::size_t ai = 4; ai < r.args.size(); ++ai)
                        for (const std::string& fl : split(r.args[ai]))
                            if (fl == "ContentPlayOnce") once = true;
                static const bool kReleaseOld = std::getenv("OMC_CARGO_ANIM_OLD") != nullptr;
                static const bool kBracketReleaseOld = std::getenv("OMC_BRACKET_RELEASE_OLD") != nullptr;
                for (AnimSlot& sl : slots)
                    if (sl.name == slot_name) {
                        if (!host_owned && r.verb == "AnimBracketStart" && ((!kReleaseOld && slot_name == "Unload") || !kBracketReleaseOld)) sl.release_on_close = true;
                        sl.group = slot_name;
                        sl.closing = closing;
                        sl.content = content;
                        sl.content_once = once;
                        if (open_rate != 1.0f) sl.rate = open_rate;
                        sl.phase_rate = all_rate;
                        if (sl.global && sl.sequence < 0 && model && !content.empty()) {
                            const int cseq = select_sequence(*model, content, seed);
                            if (cseq >= 0) {
                                sl.props = content;
                                sl.sequence = cseq;
                                sl.looping = true;
                                sl.content.clear();
                            }
                        }
                    }
            } else if ((r.verb == "AnimGroupRemove" || r.verb == "AnimBracketStop") &&
                       !r.args.empty()) {
                const std::string tgt = r.args[0];
                static const bool kUnburrowReleaseOld = std::getenv("OMC_UNBURROW_RELEASE_OLD") != nullptr;
                if (!kUnburrowReleaseOld && !host_owned && r.verb == "AnimGroupRemove") {
                    bool instant = false;
                    for (std::size_t ai = 1; ai < r.args.size(); ++ai) {
                        std::string tok;
                        for (char c : r.args[ai] + ",") {
                            if (c == ',') {
                                if (tok == "Instant") instant = true;
                                tok.clear();
                            } else {
                                tok.push_back(c);
                            }
                        }
                    }
                    if (instant) {
                        for (std::size_t k = 0; k < slots.size();) {
                            if (slots[k].name == tgt || slots[k].group == tgt)
                                slots.erase(slots.begin() + long(k));
                            else
                                ++k;
                        }
                        if (r.verb == "AnimGroupRemove")
                            if (auto git = std::find(anim_groups.begin(), anim_groups.end(), tgt); git != anim_groups.end()) {
                                anim_groups.erase(git);
                                for (int& c : cached_seq) c = -2;
                            }
                        continue;
                    }
                }
                if (host_owned && r.verb == "AnimBracketStop") {
                    bool deferred = false;
                    for (AnimSlot& sl : slots)
                        if ((sl.name == tgt || sl.group == tgt) && !sl.closing_phase && !sl.content_playing &&
                            !sl.content.empty() && sl.sequence >= 0) {
                            sl.stop_pending = true;
                            deferred = true;
                        }
                    if (deferred) continue;
                }
                static const bool kRemoveClosing = std::getenv("OMC_ANIM_REMOVE_CLOSING") != nullptr;
                if (!kRemoveClosing) {
                    bool any = false, all_closing = true;
                    for (const AnimSlot& sl : slots)
                        if (sl.name == tgt || sl.group == tgt) {
                            any = true;
                            if (!sl.closing_phase) all_closing = false;
                        }
                    if (any && all_closing) continue;
                }
                if (r.verb == "AnimGroupRemove")
                    if (auto git = std::find(anim_groups.begin(), anim_groups.end(), tgt); git != anim_groups.end()) {
                        anim_groups.erase(git);
                        for (int& c : cached_seq) c = -2;
                    }
                std::vector<std::string> closing;
                float close_rate = 1.0f;
                bool close_release = false;
                for (const AnimSlot& sl : slots)
                    if (sl.name == tgt || sl.group == tgt) {
                        closing = sl.closing;
                        close_rate = sl.phase_rate;
                        close_release = sl.release_on_close;
                        break;
                    }
                for (std::size_t k = 0; k < slots.size();) {
                    if (slots[k].name == tgt || slots[k].group == tgt)
                        slots.erase(slots.begin() + long(k));
                    else
                        ++k;
                }
                bool closed_now = closing.empty();
                if (!closing.empty()) {
                    anim_play(tgt, closing,   false,   1);
                    for (AnimSlot& sl : slots)
                        if (sl.name == tgt) {
                            sl.group = tgt;
                            sl.closing_phase = true;
                            sl.release_on_close = close_release;
                            sl.rate = close_rate;
                            sl.phase_rate = close_rate;
                            if (sl.sequence < 0) closed_now = true;
                        }
                }
                if (host_owned && closed_now && r.verb == "AnimBracketStop") bracket_closed(tgt);
            } else if ((r.verb == "StatusSet" || r.verb == "StatusIncrement" || r.verb == "StatusDecrement") &&
                       !r.args.empty()) {
                const auto it = status.find(r.args[0]);
                const int cur = it == status.end() ? 0 : it->second;
                if (r.verb == "StatusSet")
                    set_status(r.args[0], r.args.size() >= 2 ? std::atoi(r.args[1].c_str()) : 1, true);
                else if (r.verb == "StatusIncrement")
                    set_status(r.args[0], cur + 1, false);
                else
                    set_status(r.args[0], cur > 0 ? cur - 1 : 0, false);
            } else if (r.verb == "SetTintColor" && !r.args.empty() && OMC_ENV_ONCE("OMC_NO_BUS_TINT") == nullptr) {
                static const bool kTintOld = std::getenv("OMC_TINT_HDR_OLD") != nullptr;
                data::TintColorArgs ta;
                if (kTintOld) {
                    int tr = 255, tg = 255, tb = 255;
                    if (std::sscanf(r.args[0].c_str(), "%d,%d,%d", &tr, &tg, &tb) == 3) {
                        bus_tint[0] = float(tr) / 255.0f;
                        bus_tint[1] = float(tg) / 255.0f;
                        bus_tint[2] = float(tb) / 255.0f;
                        bus_tint_set = true;
                    }
                } else if (data::parse_tint_color(r.args, ta)) {
                    auto it = std::find_if(tint_layers.begin(), tint_layers.end(), [&](const TintLayer& l) { return l.key == ta.key; });
                    if (it != tint_layers.end()) tint_layers.erase(it);
                    TintLayer layer;
                    layer.key = ta.key;
                    for (int k = 0; k < 3; ++k) layer.rgb[k] = ta.rgb[std::size_t(k)];
                    tint_layers.push_back(layer);
                    retarget_tint(ta.blend_s * 1000.0f);
                }
            } else if (r.verb == "ClearTintColor" && OMC_ENV_ONCE("OMC_NO_BUS_TINT") == nullptr && OMC_ENV_ONCE("OMC_TINT_HDR_OLD") == nullptr) {
                float blend_s = 0.0f;
                std::string key;
                std::size_t ai = 0;
                if (ai < r.args.size()) {
                    char* end = nullptr;
                    const float t = std::strtof(r.args[ai].c_str(), &end);
                    if (end && end != r.args[ai].c_str() && *end == '\0') { blend_s = t > 0.0f ? t : 0.0f; ++ai; }
                }
                if (ai < r.args.size() && r.args[ai] != "{}") key = r.args[ai];
                auto it = std::find_if(tint_layers.begin(), tint_layers.end(), [&](const TintLayer& l) { return l.key == key; });
                if (it != tint_layers.end()) {
                    tint_layers.erase(it);
                    retarget_tint(blend_s * 1000.0f);
                }
            } else if ((r.verb == "AnimSetPaused" && !r.args.empty()) || r.verb == "AnimSetPausedAll") {
                static const bool kPause = std::getenv("OMC_NO_ANIM_PAUSE") == nullptr;
                if (!kPause) {
                    drop_verb(r);
                    continue;
                }
                if (r.verb == "AnimSetPausedAll") {
                    paused_all = r.args.empty() || r.args[0] != "0";
                } else {
                    const bool on = r.args.size() < 2 || r.args[1] != "0";
                    const auto it = std::find(paused_names.begin(), paused_names.end(), r.args[0]);
                    if (on && it == paused_names.end()) paused_names.push_back(r.args[0]);
                    if (!on && it != paused_names.end()) paused_names.erase(it);
                }
            } else if (r.verb == "Signal" && !r.args.empty() && OMC_ENV_ONCE("OMC_NO_ACTOR_SIGNAL") == nullptr) {
                raise("Signal", "Self", r.args[0]);
            } else if (r.verb == "Create" && !r.args.empty()) {
                if (!has_child(r.args[0])) {
                    ActorChild ch;
                    ch.name = r.args[0];
                    if (child_rules) ch.rules = child_rules(ch.name);
                    children.push_back(std::move(ch));
                }
            } else if (host_owned && r.verb == "Destroy" && r.args.empty()) {
                self_destroyed = true;
            } else if (host_owned && r.verb == "Create" && r.args.empty()) {
            } else if (host_owned && r.verb == "SetScale" && !r.args.empty()) {
                bus_scale = float(std::atof(r.args[0].c_str()));
                bus_scale_set = true;
            } else if (host_owned && r.verb == "SetOpacity") {
                opacity_from = bus_opacity_set ? bus_opacity : 1.0f;
                opacity_to = r.args.empty() ? 0.0f : float(std::atof(r.args[0].c_str()));
                opacity_blend_ms = r.args.size() >= 2 ? float(std::atof(r.args[1].c_str())) * 1000.0f : 0.0f;
                opacity_left_ms = opacity_blend_ms;
                bus_opacity = opacity_blend_ms > 0.0f ? opacity_from : opacity_to;
                bus_opacity_set = true;
            } else if (host_owned && r.verb == "ClearOpacity" && std::getenv("OMC_ACTOR_CLEAR_VERBS_OLD") == nullptr) {
                opacity_from = bus_opacity_set ? bus_opacity : 1.0f;
                opacity_to = 1.0f;
                opacity_blend_ms = r.args.empty() ? 0.0f : float(std::atof(r.args[0].c_str())) * 1000.0f;
                if (opacity_blend_ms < 0.0f) opacity_blend_ms = 0.0f;
                opacity_left_ms = opacity_blend_ms;
                bus_opacity = opacity_blend_ms > 0.0f ? opacity_from : 1.0f;
                bus_opacity_set = true;
            } else if (r.verb == "AnimSetTimeScale" && r.args.size() >= 2 && std::getenv("OMC_ANIM_TIME_SCALE_OLD") == nullptr) {
                const float v = float(std::atof(r.args[1].c_str()));
                if (v > 0.0f) anim_time_scales[r.args[0]] = v;
            } else if (r.verb == "SetWalkAnimMoveSpeed" && !r.args.empty() && std::getenv("OMC_WALK_ANIM_VERB_OLD") == nullptr) {
                const float v = float(std::atof(r.args[0].c_str()));
                walk_anim_bus = v > 0.0f ? v : 0.0f;
            } else if (host_owned && r.verb == "SetVisibility" && std::getenv("OMC_ACTOR_VISIBILITY_OLD") == nullptr) {
                bus_visible = !r.args.empty() && std::atof(r.args[0].c_str()) != 0.0;
                bus_visible_set = true;
            } else if (host_owned && r.verb == "ClearScale" && std::getenv("OMC_ACTOR_CLEAR_VERBS_OLD") == nullptr) {
                if (bus_scale_set) bus_scale = 1.0f;
            } else if (host_owned && r.verb == "ModelSwap" && !r.args.empty()) {
                if (bus_model_swap.empty()) bus_model_swap = r.args[0];
            } else if (unit_body && opacity_verb(r.verb) && OMC_ENV_ONCE("OMC_UNIT_LOOK_VERBS_OLD") == nullptr && !hides_for_good(r)) {
                forward_look(r.verb, r.args);
            } else {
                drop_verb(r);
            }
        }
        for (std::size_t ci = 0; ci < children.size();) {
            bool die = false;
            for (const ActorEventRule& cr : children[ci].rules) {
                if (cr.verb != "Destroy" || !cr.args.empty()) continue;
                if (!trigger_field_matches(cr.head, ev.head)) continue;
                if (!trigger_field_matches(cr.subject, ev.subject)) continue;
                if (!trigger_field_matches(cr.sub, ev.sub)) continue;
                if (!filters_match(cr, ev, &unanswerable_filters, nullptr)) continue;
                die = true;
                break;
            }
            if (die)
                children.erase(children.begin() + long(ci));
            else
                ++ci;
        }
    }
    queued.clear();
}

void ActorInstance::bracket_closed(const std::string& slot) {
    raise("AnimBracketState", std::string(), "AfterClosing", {{"AnimName", slot}, {"AnimBracketExitReason", "Stop"}});
}

void ActorInstance::set_status(const std::string& name, int value, bool raise_set) {
    const auto it = status.find(name);
    const int old = it == status.end() ? 0 : it->second;
    status[name] = value;
    if (old <= 0 && value > 0) raise("StatusOn", std::string(), name);
    if (old > 0 && value <= 0) raise("StatusOff", std::string(), name);
    if (raise_set) raise("StatusSet", std::string(), name);
}

static bool is_global_set(const std::vector<std::string>& props) {
    static const bool kOff = std::getenv("OMC_NO_GLOBAL_LAYER") != nullptr;
    return !kOff && !props.empty() && props[0].size() > 2 && props[0].compare(0, 2, "GL") == 0;
}

void ActorInstance::fit_slot_to_event(const std::string& slot, const ActorEvent& ev) {
    static const bool kOld = std::getenv("OMC_MORPH_ANIM_FIT_OLD") != nullptr;
    if (kOld || !model) return;
    float fit = -1.0f;
    for (const auto& kv : ev.ctx)
        if (kv.first == "FitMs") fit = float(std::atof(kv.second.c_str()));
    if (!(fit > 0.0f)) return;
    for (AnimSlot& sl : slots) {
        if (sl.name != slot || sl.looping || sl.sequence < 0 || std::size_t(sl.sequence) >= model->sequences.size()) continue;
        const float len = float(model->sequences[std::size_t(sl.sequence)].length_ms());
        if (len > 0.0f) sl.rate = len / fit;
    }
}

void ActorInstance::anim_play(const std::string& name, const std::vector<std::string>& props,
                              bool looping, int priority) {
    if (dead) return;
    for (size_t i = 0; i < slots.size();) {
        if (slots[i].name == name)
            slots.erase(slots.begin() + long(i));
        else
            ++i;
    }
    AnimSlot s;
    s.name = name;
    s.props = props;
    s.looping = looping;
    s.priority = priority;
    s.time_ms = 0;
    s.sequence = -1;
    if (model && !anim_groups.empty()) {
        std::vector<std::string> grouped = props;
        grouped.insert(grouped.end(), anim_groups.begin(), anim_groups.end());
        s.sequence = select_sequence(*model, grouped, seed);
    }
    if (model && s.sequence < 0) s.sequence = select_sequence(*model, props, seed);
    if (model && s.sequence < 0) {
        std::vector<std::string> plain;
        for (const std::string& p : props)
            if (!(p.size() == 1 && p[0] >= 'A' && p[0] <= 'Z')) plain.push_back(p);
        if (!plain.empty() && plain.size() < props.size()) s.sequence = select_sequence(*model, plain, seed);
    }
    static const bool kPropDropOld = std::getenv("OMC_ANIM_PROP_DROP_OLD") != nullptr;
    if (model && s.sequence < 0 && !kPropDropOld)
        for (std::size_t keep = props.size(); keep > 1 && s.sequence < 0;) {
            --keep;
            s.sequence = select_sequence(*model, std::vector<std::string>(props.begin(), props.begin() + long(keep)), seed);
        }
    static const bool kSlotTakes = std::getenv("OMC_NO_SLOT_TAKES") == nullptr;
    if (kSlotTakes && model && s.sequence >= 0) s.sequence = select_take(*model, s.sequence, seed, ++slot_plays);
    s.global = is_global_set(props);
    if (fit_next_ms > 0.0f && model && s.sequence >= 0) {
        const float len = clip_len(*model, s.sequence);
        if (len > fit_next_ms) s.rate = len / fit_next_ms;
    }
    slots.push_back(s);
}

void ActorInstance::anim_clear(const std::string& name) {
    for (size_t i = 0; i < slots.size(); ++i) {
        if (slots[i].name == name && !slots[i].closing_phase) {
            slots.erase(slots.begin() + long(i));
            return;
        }
    }
}

bool ActorInstance::anim_playing(const std::string& name) const {
    for (const AnimSlot& s : slots)
        if (s.name == name) return true;
    return false;
}

const AnimSlot* ActorInstance::top_slot() const {
    const AnimSlot* best = nullptr;
    for (const AnimSlot& s : slots) {
        if (s.sequence < 0) continue;
        if (s.global) continue;
        if (!best || s.priority >= best->priority) best = &s;
    }
    return best;
}

AnimSlot* ActorInstance::top_slot() {
    return const_cast<AnimSlot*>(static_cast<const ActorInstance*>(this)->top_slot());
}

int ActorInstance::current_sequence() {
    if (const AnimSlot* s = top_slot()) return s->sequence;
    return sequence_of(current());
}

bool ActorInstance::anim_paused(const std::string& slot) const {
    return paused_all || std::find(paused_names.begin(), paused_names.end(), slot) != paused_names.end();
}

ClipLayers ActorInstance::global_layers() const {
    ClipLayers out;
    for (const AnimSlot& s : slots)
        if (s.global && s.sequence >= 0) out.push_back({uint32_t(s.sequence), s.time_ms});
    return out;
}

float ActorInstance::current_time() const {
    if (const AnimSlot* s = top_slot()) return s->time_ms;
    return clock;
}

void ActorInstance::trigger(AnimState s) {
    if (dead) return;
    if (s == AnimState::Death) dead = true;
    if (s == AnimState::Attack) {
        ++swing;
        cached_seq[int(AnimState::Attack)] = -2;
    }
    if (s == AnimState::Attack || s == AnimState::Death || s == AnimState::Cast) {
        ++oneshot_plays;
        cached_seq[int(s)] = -2;
    }
    oneshot = s;
    has_oneshot = true;
    clock = 0;
}

void ActorInstance::set_air_activity(bool moving) {
    if (dead) return;
    baseline = moving ? AnimState::FlyWalk : AnimState::FlyStand;
}

void ActorInstance::set_activity(bool moving, bool gathering) {
    if (dead) return;
    baseline = moving ? AnimState::Walk
                      : (gathering ? AnimState::Gather : AnimState::Stand);
}

static bool same_layer_clips(const ClipLayers& a, const ClipLayers& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i].seq != b[i].seq || (a[i].weight > 0.0f) != (b[i].weight > 0.0f)) return false;
    return true;
}

void ActorInstance::reset_blend() {
    prev_seq = -1;
    prev_time_ms = 0.0f;
    blend_left_ms = 0.0f;
    blend_total_ms = 0.0f;
    noted_seq = -1;
    noted_time_ms = 0.0f;
    noted_loops = false;
    prev_loops = false;
    noted_layers.clear();
    prev_layers.clear();
    prev2_seq = -1;
    prev2_time_ms = 0.0f;
    prev2_loops = false;
    prev2_share = 0.0f;
    prev2_layers.clear();
}

void ActorInstance::note_pose(int seq, float time_ms, const ClipLayers* layers) {
    static const bool kBlendFromOld = std::getenv("OMC_ANIM_BLEND_FROM_OLD") != nullptr;
    const float bt = latched_blend_ms >= 0.0f ? latched_blend_ms : bus_blend_ms >= 0.0f ? bus_blend_ms : blend_time_ms;
    static const ClipLayers kNone;
    const ClipLayers& now_layers = layers ? *layers : kNone;
    const bool seq_changed = seq != noted_seq;
    const bool restarted = !kBlendFromOld && !seq_changed && !noted_loops && time_ms + 1.0f < noted_time_ms;
    const bool layers_changed = !kBlendFromOld && !same_layer_clips(now_layers, noted_layers);
    if (noted_seq >= 0 && seq >= 0 && (seq_changed || restarted || layers_changed)) {
        const bool bus_set = latched_blend_ms >= 0.0f || bus_blend_ms >= 0.0f;
        latched_blend_ms = -1.0f;
        if (bt > 0.0f) {
            const float w1 = blend_weight(), w2 = blend2_weight();
            if (!kBlendFromOld && w2 > w1) {
                prev2_share = std::min(1.0f, std::max(0.0f, w2 / std::max(1e-6f, 1.0f - w1)));
            } else if (!kBlendFromOld && w1 > 0.0f) {
                prev2_seq = prev_seq;
                prev2_time_ms = prev_time_ms;
                prev2_loops = prev_loops;
                prev2_layers = prev_layers;
                prev2_share = std::min(1.0f, std::max(0.0f, w1 / std::max(1e-6f, 1.0f - w2)));
            } else {
                prev2_seq = -1;
                prev2_layers.clear();
            }
            prev_seq = noted_seq;
            prev_time_ms = kBlendFromOld ? clock : noted_time_ms;
            prev_loops = !kBlendFromOld && noted_loops;
            if (!kBlendFromOld) prev_layers = noted_layers;
            blend_total_ms = bt;
            blend_left_ms = bt;
        } else if (bus_set) {
            blend_left_ms = 0.0f;
        }
    }
    noted_seq = seq;
    noted_time_ms = time_ms;
    if (!kBlendFromOld) noted_layers = now_layers;
    const AnimSlot* ts = top_slot();
    noted_loops = ts ? ts->looping : !has_oneshot;
}

void ActorInstance::close_bracket_now(const std::string& name) {
    std::vector<std::string> closing;
    bool release = false;
    float close_rate = 1.0f;
    for (const AnimSlot& s : slots)
        if (s.name == name) {
            closing = s.closing;
            release = s.release_on_close;
            close_rate = s.phase_rate;
        }
    for (std::size_t k = 0; k < slots.size();)
        if (slots[k].name == name) slots.erase(slots.begin() + long(k));
        else ++k;
    bool closed = closing.empty();
    if (!closing.empty()) {
        anim_play(name, closing,   false,   1);
        for (std::size_t k = 0; k < slots.size();) {
            AnimSlot& s2 = slots[k];
            if (s2.name != name) { ++k; continue; }
            s2.group = name;
            s2.closing_phase = true;
            s2.release_on_close = release;
            s2.rate = close_rate;
            s2.phase_rate = close_rate;
            if (s2.sequence < 0) {
                closed = true;
                slots.erase(slots.begin() + long(k));
            } else {
                ++k;
            }
        }
    }
    if (closed) bracket_closed(name);
}

void ActorInstance::settle_brackets() {
    for (int guard = 0; guard < 4; ++guard) {
        bool changed = false;
        for (std::size_t k = 0; k < slots.size(); ++k) {
            AnimSlot& s = slots[k];
            if (s.global || s.sequence >= 0) continue;
            const std::string name = s.name;
            if (s.closing_phase) {
                slots.erase(slots.begin() + long(k));
                bracket_closed(name);
                changed = true;
                break;
            }
            if (!s.content.empty()) {
                const int cseq = model ? select_sequence(*model, s.content, seed) : -1;
                const std::vector<std::string> content = s.content;
                s.content.clear();
                if (cseq >= 0) {
                    s.props = content;
                    s.sequence = cseq;
                    s.looping = !s.content_once;
                    s.time_ms = 0.0f;
                    s.content_playing = true;
                } else if (s.content_once) {
                    close_bracket_now(name);
                }
                changed = true;
                break;
            }
            if (s.content_once) {
                close_bracket_now(name);
                changed = true;
                break;
            }
        }
        if (!changed) break;
    }
}

void ActorInstance::advance(float dt_ms) {
    for (ActorChild& ch : children) {
        ch.alive_ms += dt_ms;
        if (ch.rig) ch.rig->advance(dt_ms);
    }
    last_events.clear();
    if (!lookats.empty()) advance_lookats(dt_ms);
    if (host_owned) settle_brackets();
    if (turret_bone >= 0 && turret_rate_rad > 0.0f) {
        const float dt = dt_ms / 1000.0f;
        const float two_pi = 6.2831853f;
        auto wrap = [&](float a) { while (a > 3.1415927f) a -= two_pi; while (a < -3.1415927f) a += two_pi; return a; };
        if (!turret_has_goal && turret_spin) {
            turret_yaw = wrap(turret_yaw + turret_idle_rate_rad * dt);
        } else {
            if (turret_has_goal) {
                turret_fidget_offset = 0.0f;
                turret_fidget_turning = false;
                turret_fidget_wait_s = -1.0f;
            } else if (turret_had_goal && turret_hold) {
                turret_fidget_offset = wrap(turret_yaw - turret_start_rad);
                turret_fidget_turning = false;
                turret_fidget_wait_s = -1.0f;
            } else if (turret_fidget_max_s > 0.0f && turret_fidget_rate_rad > 0.0f) {
                auto roll = [&]() {
                    if (turret_fidget_rng == 0) turret_fidget_rng = std::uint32_t(seed * 2654435761ull) | 1u;
                    turret_fidget_rng ^= turret_fidget_rng << 13;
                    turret_fidget_rng ^= turret_fidget_rng >> 17;
                    turret_fidget_rng ^= turret_fidget_rng << 5;
                    return float(turret_fidget_rng >> 8) / 16777216.0f;
                };
                if (turret_fidget_wait_s < 0.0f) turret_fidget_wait_s = turret_fidget_min_s + (turret_fidget_max_s - turret_fidget_min_s) * roll();
                turret_fidget_wait_s -= dt;
                if (turret_fidget_wait_s <= 0.0f) {
                    turret_fidget_wait_s = turret_fidget_min_s + (turret_fidget_max_s - turret_fidget_min_s) * roll();
                    if (roll() < turret_fidget_chance) {
                        turret_fidget_offset = wrap(turret_fidget_offset + (roll() * 2.0f - 1.0f) * turret_fidget_turn_rad);
                        turret_fidget_turning = true;
                    }
                }
            }
            float goal = turret_has_goal ? turret_goal : turret_start_rad + turret_fidget_offset;
            if (turret_arc_rad < two_pi - 1e-3f) {
                const float half = turret_arc_rad * 0.5f;
                const float rel = wrap(goal - turret_start_rad);
                goal = turret_start_rad + std::max(-half, std::min(half, rel));
            }
            const float d = wrap(goal - turret_yaw);
            const float step = (turret_fidget_turning ? turret_fidget_rate_rad : turret_rate_rad) * dt;
            if (std::fabs(d) <= step) turret_fidget_turning = false;
            turret_yaw = wrap(std::fabs(d) <= step ? goal : turret_yaw + (d > 0.0f ? step : -step));
        }
        turret_had_goal = turret_has_goal;
    }
    if (blend_left_ms > 0.0f) {
        blend_left_ms -= dt_ms;
        if (model && prev_seq >= 0 && std::size_t(prev_seq) < model->sequences.size()) {
            const float len = float(model->sequences[std::size_t(prev_seq)].length_ms());
            prev_time_ms += dt_ms;
            if (prev_loops && len > 0.0f && prev_time_ms >= len) prev_time_ms -= len * float(int(prev_time_ms / len));
            if (prev_time_ms > len) prev_time_ms = len;
        }
        if (model)
            for (ClipLayer& pl : prev_layers) {
                const float len = clip_len(*model, int(pl.seq));
                pl.time_ms += dt_ms;
                if (len > 0.0f && pl.time_ms >= len) pl.time_ms -= len * float(int(pl.time_ms / len));
            }
        if (model && prev2_seq >= 0) {
            const float len = clip_len(*model, prev2_seq);
            prev2_time_ms += dt_ms;
            if (prev2_loops && len > 0.0f && prev2_time_ms >= len) prev2_time_ms -= len * float(int(prev2_time_ms / len));
            if (len > 0.0f && prev2_time_ms > len) prev2_time_ms = len;
            for (ClipLayer& pl : prev2_layers) {
                const float ll = clip_len(*model, int(pl.seq));
                pl.time_ms += dt_ms;
                if (ll > 0.0f && pl.time_ms >= ll) pl.time_ms -= ll * float(int(pl.time_ms / ll));
            }
        }
        if (blend_left_ms <= 0.0f) {
            blend_left_ms = 0.0f;
            prev_seq = -1;
            prev_layers.clear();
            prev2_seq = -1;
            prev2_layers.clear();
        }
    }
    if (!model) return;
    for (AnimSlot& gl : slots) {
        if (!gl.global || gl.sequence < 0 || anim_paused(gl.name)) continue;
        const float len = clip_len(*model, gl.sequence);
        float gscale = 1.0f;
        if (!anim_time_scales.empty())
            if (auto ts = anim_time_scales.find(gl.name); ts != anim_time_scales.end()) gscale = ts->second;
        float to = gl.time_ms + dt_ms * gscale;
        if (len > 0.0f && to >= len) {
            if (gl.looping) {
                to -= len * float(int(to / len));
            } else {
                to = len;
                if (!gl.closing_phase && !gl.content.empty()) {
                    const int cseq = select_sequence(*model, gl.content, seed);
                    if (cseq >= 0) {
                        gl.props = gl.content;
                        gl.sequence = cseq;
                        gl.looping = true;
                        to = 0.0f;
                    }
                    gl.content.clear();
                }
            }
        }
        gl.time_ms = to;
    }
    if (paused_all) return;
    if (const AnimSlot* ps = top_slot(); ps && anim_paused(ps->name)) return;
    if (AnimSlot* sl = top_slot()) {
        static const bool kBaseClockOld = std::getenv("OMC_ANIM_BASE_CLOCK_OLD") != nullptr;
        if (!kBaseClockOld) advance_base(dt_ms, false);
        const float len = clip_len(*model, sl->sequence);
        const float from = sl->time_ms;
        float scale = 1.0f;
        if (!anim_time_scales.empty())
            if (auto ts = anim_time_scales.find(sl->name); ts != anim_time_scales.end()) scale = ts->second;
        float to = from + dt_ms * sl->rate * scale;
        if (to <= len) {
            collect_events(*model, uint32_t(sl->sequence), from, to, last_events);
        } else {
            collect_events(*model, uint32_t(sl->sequence), from, len, last_events);
            if (sl->looping) {
                float rem = to - len;
                if (rem > len) rem = len;
                collect_events(*model, uint32_t(sl->sequence), 0.0f, rem, last_events);
            }
        }
        const bool just_finished = !sl->looping && from < len && to >= len;
        const std::string finished_slot = just_finished ? sl->name : std::string();
        if (to >= len) to = sl->looping ? to - len * float(int(to / len)) : len;
        sl->time_ms = to;
        const bool closing_done = just_finished && host_owned && sl->closing_phase;
        bool once_done = just_finished && host_owned && sl->content_once && sl->content_playing && !sl->closing_phase;
        if (just_finished && host_owned && !sl->closing_phase && !sl->content_playing && !sl->content.empty()) {
            raise("AnimBracketState", std::string(), "AfterOpening", {{"AnimName", finished_slot}});
            if (sl->stop_pending) {
                raise("AnimDone", std::string(), "Complete", {{"AnimName", finished_slot}});
                close_bracket_now(finished_slot);
                return;
            }
        }
        if (just_finished && !sl->closing_phase && !sl->content.empty()) {
            int cseq = select_sequence(*model, sl->content, seed);
            static const bool kContentTakes = std::getenv("OMC_NO_SLOT_TAKES") == nullptr;
            if (kContentTakes && cseq >= 0) cseq = select_take(*model, cseq, seed, ++slot_plays);
            if (cseq >= 0) {
                sl->props = sl->content;
                sl->sequence = cseq;
                sl->looping = !(host_owned && sl->content_once);
                sl->time_ms = 0.0f;
                sl->rate = sl->phase_rate;
                sl->content_playing = true;
            } else if (host_owned && sl->content_once) {
                once_done = true;
            }
            sl->content.clear();
        }
        if (just_finished)
            raise("AnimDone", std::string(), "Complete", {{"AnimName", finished_slot}});
        const bool drop_once = just_finished && sl->clip_once && !baseline_stopped && !sl->closing_phase && sl->content.empty();
        if (just_finished && !host_owned && sl->closing_phase && sl->release_on_close) {
            for (std::size_t k = 0; k < slots.size(); ++k)
                if (slots[k].name == finished_slot && slots[k].closing_phase && slots[k].release_on_close) {
                    slots.erase(slots.begin() + long(k));
                    break;
                }
            bracket_closed(finished_slot);
        } else if (closing_done) {
            bracket_closed(finished_slot);
        } else if (once_done) {
            close_bracket_now(sl->name);
        } else if (drop_once) {
            for (std::size_t k = 0; k < slots.size(); ++k)
                if (slots[k].name == finished_slot && slots[k].clip_once) {
                    slots.erase(slots.begin() + long(k));
                    break;
                }
        }
        return;
    }
    advance_base(dt_ms, true);
}

void ActorInstance::advance_base(float dt_ms, bool collect) {
    if (!model) return;
    const int seq = sequence_of(current());
    const float len = clip_len(*model, seq);
    const float dt = (current() == AnimState::Walk) ? dt_ms * walk_scale : dt_ms;
    const float from = clock;
    const float to = clock + dt;
    if (collect && to <= len) {
        collect_events(*model, uint32_t(seq), from, to, last_events);
    } else if (collect) {
        collect_events(*model, uint32_t(seq), from, len, last_events);
        if (!has_oneshot) {
            float rem = to - len;
            if (rem > len) rem = len;
            collect_events(*model, uint32_t(seq), 0.0f, rem, last_events);
        }
    }
    clock = to;
    if (has_oneshot) {
        if (current() == AnimState::Death) {
            if (clock > len) clock = len;
        } else if (clock >= len) {
            has_oneshot = false;
            clock = 0;
        }
    } else if (clock >= len) {
        clock -= len * float(int(clock / len));
        static const bool kIdleTakes = std::getenv("OMC_NO_IDLE_TAKES") == nullptr;
        const AnimState st = current();
        if (kIdleTakes && (st == AnimState::Stand || st == AnimState::FlyStand)) {
            ++idle_loops;
            const int before = cached_seq[int(st)];
            cached_seq[int(st)] = -2;
            if (sequence_of(st) != before) clock = 0.0f;
        }
        static const bool kWalkTakes = std::getenv("OMC_NO_WALK_TAKES") == nullptr;
        if (kWalkTakes && (st == AnimState::Walk || st == AnimState::FlyWalk)) {
            ++walk_loops;
            const int before = cached_seq[int(st)];
            cached_seq[int(st)] = -2;
            if (sequence_of(st) != before) clock = 0.0f;
        }
    }
}

std::vector<Mat4> ActorInstance::pose_now() {
    if (!model) return {};
    return pose(*model, uint32_t(current_sequence()), current_time());
}

bool ActorInstance::attachment(const std::string& name, Mat4& out) {
    if (!model) return false;
    return attachment_transform(*model, name, uint32_t(current_sequence()), current_time(), out);
}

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

static float presentation_random(std::uint32_t unit, std::uint32_t count, std::uint64_t salt) {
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

void ActorDriver::observe(const sim::World& world, float dt_ms, bool sim_ticked) {
    const std::vector<sim::Unit>& units = world.units();
    if (shadows.size() < units.size()) shadows.resize(units.size());
    if (actors.size() < units.size()) actors.resize(units.size());

    static const bool kUpgradeEvents = std::getenv("OMC_NO_UPGRADE_EVENTS") == nullptr;
    if (kUpgradeEvents && validate_player) {
        std::set<int> players;
        for (const sim::Unit& u : units)
            if (u.alive && u.player >= 0) players.insert(u.player);
        for (int p : players) {
            const std::vector<std::string>& done = world.researched(p);
            std::size_t& seen = upgrades_seen[p];
            for (; seen < done.size(); ++seen)
                for (std::size_t i = 0; i < units.size() && i < shadows.size(); ++i)
                    if (shadows[i].known && units[i].alive && units[i].player == p)
                        actors[i].raise("Upgrade", done[seen], "Add");
        }
    }

    static const bool kFinishOld = std::getenv("OMC_BURROW_FINISH_OLD") != nullptr;
    for (size_t i = 0; i < units.size(); ++i) {
        const sim::Unit& u = units[i];
        Shadow& s = shadows[i];
        auto burrow_finish = [&]() {
            s.burrow_finish_ms = -1.0f;
            const BurrowPair bp = burrow_pair(u.catalog_id);
            const bool down = s.burrow_finish_down;
            const std::string& abil = down ? bp.down_ability : bp.up_ability;
            if (!abil.empty())
                actors[i].raise("AbilMorph", abil, "Finish",
                                {{"AbilKey", down ? bp.down_key : bp.up_key},
                                 {"MorphFrom", down ? u.catalog_id : bp.variant},
                                 {"MorphTo", down ? bp.variant : u.catalog_id}});
        };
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
            a.unit_body = true;
            a.model = (u.id < models.size() && models[u.id]) ? models[u.id] : default_model;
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
            } else if (!(u.attributes & sim::kAttrStructure)) {
                a.facing = float(u.facing.to_double());
                a.facing_known = true;
            }
            if (!s.created_raised && u.alive && !u.constructing && world.tick() > 0)
                a.raise("UnitBirth", u.catalog_id, placed_unit ? "Suppressed" : "Normal", {{"ExactSub", "1"}});
            if (!s.created_raised) {
                a.raise("ActorCreation", u.catalog_id, std::string(), creation_ctx(a, u.player, validate_player));
                s.created_raised = true;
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

        if (u.id < models.size() && models[u.id] && models[u.id] != a.model) {
            a.model = models[u.id];
            for (int& c : a.cached_seq) c = -2;
            for (AnimSlot& sl : a.slots)
                sl.sequence = select_sequence(*a.model, sl.props, a.seed);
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

            if (u.alive && u.flying != s.flying)
                a.trigger(u.flying ? AnimState::FlyStart : AnimState::FlyEnd);
            if (u.alive && !u.flying && s.flying && u.speed.raw() == 0 &&
                u.id < spawn_facing_set.size() && spawn_facing_set[u.id]) {
                a.facing = spawn_facing[u.id];
                a.facing_known = true;
            }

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

            if (kFinishOld && s.burrow_finish_ms >= 0.0f && burrow_pair && !u.catalog_id.empty()) {
                s.burrow_finish_ms -= dt_ms;
                if (s.burrow_finish_ms <= 0.0f) burrow_finish();
            }

            {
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
                            if (!kFinishOld && s.depot_sim_timed) {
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

            bool moving = (u.x != s.x || u.y != s.y);
            if (moving != s.moving) {
                a.raise("UnitMovementUpdate", u.catalog_id, moving ? "Walk" : "Stand");
                s.moving = moving;
            }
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
            {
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
                static const bool kTurnHoldOld = std::getenv("OMC_FIDGET_TURN_HOLD_OLD") != nullptr;
                const bool keep_idle_turn = !kTurnHoldOld && dx == 0.0 && dy == 0.0 && u.target == sim::kNoTarget && u.facing.raw() == s.sim_facing_raw;
                if (!kSimFacingOld && !immobile_placed && !mining && s.sim_facing_follow && !keep_idle_turn) {
                    a.facing = float(u.facing.to_double());
                    a.facing_known = true;
                } else if (dx != 0.0 || dy != 0.0) {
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

            s.alive = u.alive;
            s.x = u.x; s.y = u.y; s.cooldown = u.cooldown; s.cast_count = u.cast_count;
            s.flying = u.flying;
            s.burrowed = burrow_state(u);
        }

        if (!kFinishOld && s.burrow_finish_ms >= 0.0f && burrow_pair && !u.catalog_id.empty()) {
            if (s.burrow_sim_timed) {
                if (sim_ticked && u.burrow_timer.raw() <= 0) burrow_finish();
            } else {
                s.burrow_finish_ms -= dt_ms;
                if (s.burrow_finish_ms <= 0.0f) burrow_finish();
            }
        }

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

        a.advance(dt_ms);
        a.pump(dt_ms);
        trace_drops(u.catalog_id, a.dropped_verbs);
        a.fit_next_ms = 0.0f;
        if (audio && !a.last_events.empty())
            emit_event_cues(*audio, a.last_events, u.id);
    }
}

}
