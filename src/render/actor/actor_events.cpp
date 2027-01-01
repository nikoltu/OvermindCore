#include "actor_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "omc/core/env_once.hpp"
#include "omc/data/catalog.hpp"
#include "omc/render/actor_rules.hpp"
#include "omc/render/actor_support.hpp"
#include "omc/render/anim_select.hpp"
#include "omc/render/audio_sink.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/quality.hpp"

namespace omc::render {

namespace {

bool trigger_field_matches(const std::string& authored, const std::string& actual) {
    return authored.empty() || (authored.size() == 1 && authored[0] == '*') || authored == actual;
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

int actor_term(const std::string& key, const std::string& value, const ActorEventRule& r, const ActorInstance* self) {
    if (key == "IsInEditor") return 0;
    if (key == "IsDuringReplay") return actor_during_replay() ? 1 : 0;
    if (!self) return -1;
    if (key == "PassChance") {
        std::uint64_t row = 0;
        while (row < self->event_rules.size() && &self->event_rules[std::size_t(row)] != &r) ++row;
        const float roll = presentation_random(std::uint32_t(self->seed), self->events_seen, 0x5555ull + (row << 40));
        return roll * 100.0f < float(std::atof(value.c_str())) ? 1 : 0;
    }
    if (key == "ModelName") {
        const std::string& link = self->bus_model_swap.empty() ? self->model_link : self->bus_model_swap;
        if (!link.empty()) return link == value ? 1 : 0;
    }
    return -1;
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
        if (!actor_terms_old()) {
            const int known = actor_term(fkey, f.second, r, self);
            if (known >= 0) {
                if ((known == 1) == negated) return false;
                continue;
            }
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
            anim_play(r.args[0], a2.props, true,   1, a2.full_match);
            time_slot(r.args[0], a2);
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
    static const bool kSendEventsOld = std::getenv("OMC_ACTOR_SEND_EVENTS_OLD") != nullptr;
    sending = !kSendEventsOld;
    pump(0.0f);
    sending = false;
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

void ActorInstance::expire_timers(float dt_ms) {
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
}

void ActorInstance::send_to_child(const ActorEventRule& r) {
    static const bool kChildLookOld = std::getenv("OMC_CHILD_LOOK_VERBS_OLD") != nullptr;
    bool taken = false;
    for (std::size_t ci = 0; ci < children.size(); ++ci) {
        if (children[ci].name != r.target) continue;
        taken = true;
        if (r.verb == "Destroy" && r.args.empty()) {
            children.erase(children.begin() + long(ci));
        } else if (r.verb == "AnimPlay" && r.args.size() >= 2 && children[ci].rig) {
            const AnimArgs ta = anim_args_of(r.args);
            children[ci].rig->anim_play(r.args[0], ta.props, ta.looping, 2, ta.full_match);
            children[ci].rig->time_slot(r.args[0], ta);
            children[ci].rig->report_missing_clip(r.args[0]);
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
    constexpr std::size_t kMost = 64;
    if (!taken && r.verb.rfind("SoundSet", 0) == 0 && sounds_sent.size() < kMost && OMC_ENV_ONCE("OMC_NOISE_TARGET_OLD") == nullptr) sounds_sent.push_back(r);
    else if (!taken) ++dropped_verbs[r.verb + " -> " + r.target];
}

bool ActorInstance::keep_ref(const ActorEventRule& r) {
    static const bool old = std::getenv("OMC_EFFECT_REFS_OLD") != nullptr;
    constexpr std::size_t kMost = 64;
    const auto scoped = [](const std::string& s) { return s.compare(0, 9, "::global.") == 0 || s.compare(0, 8, "::scope.") == 0; };
    const bool sets = (r.verb == "RefSet" || r.verb == "RefClear") && r.target.empty() && !r.args.empty() && scoped(r.args[0]);
    if (old || (!sets && !scoped(r.target)) || refs_sent.size() >= kMost) return false;
    refs_sent.push_back(r);
    if (sets && r.args.size() > 1 && r.args[1] == "::LastCreated") refs_sent.back().args[1] = children.empty() ? last_made : children.back().name;
    return true;
}

bool ActorInstance::route_rule(const ActorEventRule& r, std::size_t& done) {
    if (r.verb == "Create" && !r.args.empty() && r.target.empty()) last_made = r.args[0];
    if (keep_ref(r)) {
        ++done;
        ++rules_fired;
        return true;
    }
    if ((r.verb == "LookAtEngage" || r.verb == "LookAtDisengage" || r.verb == "LookAtStop") && !r.target.empty() &&
        OMC_ENV_ONCE("OMC_LOOKAT_OLD") == nullptr) {
        lookat_verb(r.target, r.verb);
        ++done;
        ++rules_fired;
        return true;
    }
    if (route_sends > 0) {
        const bool material = r.verb.rfind("ModelMaterial", 0) == 0;
        const bool aimed = !r.target.empty() && r.target != "::Self" && r.target != "::Main";
        const bool unit_side = route_sends > 1 && ((r.verb == "Create" && !r.args.empty()) || r.verb.rfind("Anim", 0) == 0);
        if (material || aimed || unit_side) {
            outbox.push_back(r);
            ++done;
            return true;
        }
    }
    static const bool kBlendVerbOld = std::getenv("OMC_ANIM_BLEND_VERB_OLD") != nullptr;
    if (!kBlendVerbOld && r.target.empty() && r.verb == "AnimBlendTimeApply") {
        const float v = r.args.empty() ? -1.0f : float(std::atof(r.args[0].c_str())) * 1000.0f;
        bus_blend_ms = r.args.empty() ? -1.0f : (v > 0.0f ? v : 0.0f);
        ++done;
        return true;
    }
    if (!kBlendVerbOld && r.target.empty() && r.verb.rfind("Anim", 0) == 0) latched_blend_ms = bus_blend_ms;
    static const bool kTargetOnHost = std::getenv("OMC_ACTOR_TARGET_ON_HOST") != nullptr;
    if (!kTargetOnHost && !r.target.empty() && r.target != "::Host" && r.target != "::Self" && r.target != "::Main") {
        send_to_child(r);
        ++done;
        return true;
    }
    return false;
}

static bool instant_bracket(const ActorEventRule& r, std::size_t first) {
    static const bool kOld = std::getenv("OMC_INSTANT_BRACKET_OLD") != nullptr;
    if (kOld) return false;
    for (std::size_t i = first; i < r.args.size(); ++i)
        if (("," + r.args[i] + ",").find(",Instant,") != std::string::npos) return true;
    return false;
}

void ActorInstance::end_clip(const std::string& slot) {
    for (AnimSlot& sl : slots)
        if (model && sl.name == slot && sl.sequence >= 0 && std::size_t(sl.sequence) < model->sequences.size()) sl.time_ms = std::nextafter(float(model->sequences[std::size_t(sl.sequence)].length_ms()), 0.0f);
}

void ActorInstance::start_slot(const ActorEventRule& r, const ActorEvent& ev,
                               std::set<std::string>& bracket_started) {
    static const bool kBracketFirstOld = std::getenv("OMC_ATTACK_ELEVATION_OLD") != nullptr;
    static const bool kBracesEmpty = std::getenv("OMC_ANIM_GROUP_BRACES_AS_CLIP") == nullptr;
    const bool bare_group = kBracesEmpty && r.verb == "AnimGroupApply" && r.args.size() >= 3 && !r.args[0].empty() &&
                            r.args[1] == "{}" && r.args[2] == "{}";
    if (r.args.size() < 2 || bare_group) {
        if (r.verb == "AnimGroupApply" && (r.args.size() == 1 || bare_group) && !r.args[0].empty()) {
            if (std::find(anim_groups.begin(), anim_groups.end(), r.args[0]) == anim_groups.end()) {
                const std::vector<std::string> before = anim_groups;
                anim_groups.push_back(r.args[0]);
                for (int& c : cached_seq) c = -2;
                regroup_loops(before);
            }
            return;
        }
        drop_verb(r);
        return;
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
    if (!kBracketFirstOld && ev.head == "WeaponStart" && r.verb == "AnimBracketStart" && !bracket_started.insert(slot_name).second) return;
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
    if (!morph_edge && r.verb == "AnimBracketStart" && instant_bracket(r, 4)) end_clip(slot_name);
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
}

void ActorInstance::stop_slot(const ActorEventRule& r) {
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
                    const std::vector<std::string> before = anim_groups;
                    anim_groups.erase(git);
                    for (int& c : cached_seq) c = -2;
                    regroup_loops(before);
                }
            return;
        }
    }
    const bool at_once = r.verb == "AnimBracketStop" && instant_bracket(r, 1);
    if (host_owned && r.verb == "AnimBracketStop" && !at_once) {
        bool deferred = false;
        for (AnimSlot& sl : slots)
            if ((sl.name == tgt || sl.group == tgt) && !sl.closing_phase && !sl.content_playing &&
                !sl.content.empty() && sl.sequence >= 0) {
                sl.stop_pending = true;
                deferred = true;
            }
        if (deferred) return;
    }
    static const bool kRemoveClosing = std::getenv("OMC_ANIM_REMOVE_CLOSING") != nullptr;
    if (!kRemoveClosing) {
        bool any = false, all_closing = true;
        for (const AnimSlot& sl : slots)
            if (sl.name == tgt || sl.group == tgt) {
                any = true;
                if (!sl.closing_phase) all_closing = false;
            }
        if (any && all_closing) return;
    }
    if (r.verb == "AnimGroupRemove")
        if (auto git = std::find(anim_groups.begin(), anim_groups.end(), tgt); git != anim_groups.end()) {
            const std::vector<std::string> before = anim_groups;
            anim_groups.erase(git);
            for (int& c : cached_seq) c = -2;
            regroup_loops(before);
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
        if (at_once) end_clip(tgt);
    }
    if (host_owned && closed_now && r.verb == "AnimBracketStop") bracket_closed(tgt);
}

void ActorInstance::destroy_children(const ActorEvent& ev) {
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

void ActorInstance::pump(float dt_ms) {
    if (tint_left_ms > 0.0f) advance_tint(dt_ms);
    advance_opacity(dt_ms);
    for (ActorChild& ch : children)
        if (ch.look_sent && ch.rig) ch.rig->advance_opacity(dt_ms);
    if (event_rules.empty()) return;

    expire_timers(dt_ms);

    constexpr std::size_t kMaxDispatchPerTick = 64;
    std::size_t done = 0;
    for (std::size_t qi = 0; qi < queued.size(); ++qi) {
        if (sending && qi > 0) break;
        if (done >= kMaxDispatchPerTick) {
            bus_overflow += queued.size() - qi;
            break;
        }
        const ActorEvent ev = queued[qi];
        ++events_seen;
        bool exact_sub = false;
        for (const auto& c : ev.ctx)
            if (c.first == "ExactSub") exact_sub = true;
        std::set<std::string> bracket_started;
        for (const ActorEventRule& r : event_rules) {
            if (exact_sub && r.sub != ev.sub) continue;
            if (!trigger_field_matches(r.head, ev.head)) continue;
            if (!trigger_field_matches(r.subject, ev.subject)) continue;
            if (!trigger_field_matches(r.sub, ev.sub)) continue;
            if (!filters_match(r, ev, &unanswerable_filters, &status, this)) continue;
            if (route_rule(r, done)) continue;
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
                anim_play(r.args[0], a2.props, a2.looping,   1, a2.full_match);
                report_missing_clip(r.args[0]);
                fit_slot_to_event(r.args[0], ev);
                time_slot(r.args[0], a2);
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
                set_clear_blend(r.args);
                anim_clear(r.args[0]);
            } else if (r.verb == "AnimClearAllBut" && !r.args.empty() && !anim_clear_old()) {
                anim_clear_all_but(r.args[0]);
            } else if (r.verb == "AnimGroupApply" || r.verb == "AnimBracketStart") {
                start_slot(r, ev, bracket_started);
            } else if ((r.verb == "AnimGroupRemove" || r.verb == "AnimBracketStop") &&
                       !r.args.empty()) {
                stop_slot(r);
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
            } else if (r.verb == "AnimSetCompletion" && r.args.size() >= 2 && std::getenv("OMC_ANIM_COMPLETION_OLD") == nullptr) {
                complete_slot(r.args[0], float(std::atof(r.args[1].c_str())) / 100.0f);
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
            } else if (unit_body && r.verb == "TextureSelectBySlot" && !r.args.empty() && r.args[0] == "main" && OMC_ENV_ONCE("OMC_TEXTURE_SLOT_MESSAGE_OLD") == nullptr) {
                slot_chosen = slot_seeded = true;
                slot_wish.clear();
                for (std::size_t k = 1; k < r.args.size(); ++k) slot_wish += r.args[k] + " ";
            } else if (unit_body && r.verb == "TextureSelectById") {
                const std::string id = r.args.empty() || r.args[0] == "{}" ? std::string() : r.args[0];
                textures_seeded = textures_seeded || id.empty();
                texture_picks.erase(id.empty() ? texture_picks.begin() : std::remove(texture_picks.begin(), texture_picks.end(), id), texture_picks.end());
                if (!id.empty()) texture_picks.push_back(id);
            } else if (unit_body && opacity_verb(r.verb) && OMC_ENV_ONCE("OMC_UNIT_LOOK_VERBS_OLD") == nullptr && !hides_for_good(r)) {
                forward_look(r.verb, r.args);
            } else {
                drop_verb(r);
            }
        }
        destroy_children(ev);
    }
    if (sending && !queued.empty()) queued.erase(queued.begin());
    else queued.clear();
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

}
