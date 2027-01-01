#include "match_internal.hpp"
#include "omc/app/match_bytes.hpp"

namespace omc::app {

std::vector<ScriptActors::Said> ScriptActors::said_to_the_living(const MatchContext& ctx) const {
    std::vector<Said> out;
    for (const Said& one : said)
        if (one.to != Said::To::Unit || (one.id < ctx.world.units().size() && ctx.world.units()[std::size_t(one.id)].alive)) out.push_back(one);
    return out;
}

void ScriptActors::keep(const MatchContext& ctx, Said one) {
    if (!MatchBytes::on()) return;
    if (said.size() >= said_limit) {
        said = said_to_the_living(ctx);
        said_limit = std::max(said_limit, said.size() * 2);
    }
    said.push_back(std::move(one));
}

void ScriptActors::say_again(const MatchContext& ctx, MatchScene& scene, const std::vector<Said>& all) {
    for (const Said& one : all) switch (one.to) {
        case Said::To::Unit: message(ctx, std::uint32_t(one.id), one.actor, one.text); break;
        case Said::To::NewPoint: point_create(ctx, scene, one.actor); break;
        case Said::To::Point: point_send(ctx, scene, one.id, one.text); break;
        case Said::To::Doodads: doodad_message(ctx, scene, one.doodads, one.text); break;
    }
}

bool ScriptActors::message(const MatchContext& ctx, std::uint32_t id, const std::string& actor,
                           const std::string& message) {
    if (id >= ctx.world.units().size() || !ctx.world.units()[id].alive) return false;
    ScriptActorMessage m;
    m.unit = id;
    m.actor = actor;
    std::size_t at = 0;
    while (at < message.size()) {
        const std::size_t e = message.find(' ', at);
        std::string w = message.substr(at, e == std::string::npos ? std::string::npos : e - at);
        static const bool kBracesOld = std::getenv("OMC_SCRIPT_ATTACH_BRACES_OLD") != nullptr;
        static const bool kEndOld = std::getenv("OMC_SCRIPT_BRACE_END_OLD") != nullptr;
        if (!kBracesOld && w.find_first_of(kEndOld ? "{" : "{}") != std::string::npos) {
            std::string t;
            for (char c : w)
                if (c != '{' && c != '}') t.push_back(c);
            w = std::move(t);
        }
        if (!w.empty()) m.words.push_back(w);
        if (e == std::string::npos) break;
        at = e + 1;
    }
    if (m.words.empty()) return false;
    if (m.words[0] == "RefSet") return !actor.empty();
    keep(ctx, {Said::To::Unit, id, actor, message, {}});
    pending.push_back(std::move(m));
    return true;
}

bool ScriptActors::type_anims(const MatchContext& ctx, MatchScene& scene, const std::map<std::string,
                              std::vector<std::pair<std::string, bool>>>& all) {
    if (!ctx.models || !ctx.store) return false;
    std::set<std::string> types = std::move(anim_types);
    for (const auto& [type, files] : all) types.insert(type);
    anim_types.clear();
    for (const std::string& type : types) {
        const auto it = all.find(type);
        static const std::vector<std::pair<std::string, bool>> kNone;
        if (it != all.end()) anim_types.insert(type);
        if (!ctx.models->set_type_anims(*ctx.store, type, it == all.end() ? kNone : it->second)) continue;
        const formats::Model* m = ctx.models->model_for(type);
        for (render::ActorInstance& a : scene.driver.actors) {
            if (a.model != m) continue;
            for (int& c : a.cached_seq) c = -2;
            for (render::AnimSlot& sl : a.slots)
                if (sl.sequence >= 0) sl.sequence = render::select_sequence(*m, sl.props, a.seed);
            a.late_clips();
            a.reset_blend();
        }
    }
    return true;
}

void ScriptActors::reset_type_anims(const MatchContext& ctx) {
    anim_types.clear();
    if (ctx.models) ctx.models->clear_type_anims();
}

static bool hosted_birth_old() {
    static const bool old = std::getenv("OMC_HOSTED_BIRTH_OLD") != nullptr;
    return old;
}

void ScriptActors::flush_messages(const MatchContext& ctx, MatchScene& scene) {
    std::vector<ScriptActorMessage> keep;
    for (ScriptActorMessage& m : pending) {
        if (m.unit >= ctx.world.units().size() || !ctx.world.units()[m.unit].alive) continue;
        if (m.unit >= scene.driver.shadows.size() || !scene.driver.shadows[m.unit].known ||
            m.unit >= scene.driver.actors.size()) {
            keep.push_back(std::move(m));
            continue;
        }
        render::ActorInstance& a = scene.driver.actors[m.unit];
        const std::string verb = m.words[0];
        const std::vector<std::string> args(m.words.begin() + 1, m.words.end());
        if (m.actor.empty()) {
            const std::size_t before = a.unhandled_verbs;
            a.send(verb, args);
            if (a.unhandled_verbs == before) ++messages_applied;
            continue;
        }
        if (verb == "Create" || verb == "CreateModel") {
            std::string site;
            for (const std::string& w : args) site += (site.empty() ? "" : " ") + w;
            if (site.empty()) site = "Ref_Origin";
            static const bool kSiteOld = std::getenv("OMC_SITE_OPS_OLD") != nullptr;
            const bool twin = !kSiteOld && verb == "CreateModel" && a.has_child(m.actor) &&
                std::none_of(a.children.begin(), a.children.end(), [&](const render::ActorChild& ch) {
                    return ch.name == m.actor && (ch.site == site || ch.site.empty()); });
            if (twin) a.children.emplace_back().name = m.actor;
            if (!a.has_child(m.actor)) a.send("Create", {m.actor});
            if (verb == "CreateModel" && ctx.models && ctx.store)
                for (render::ActorChild& ch : a.children)
                    if (ch.name == m.actor && !ch.rig)
                        if (const formats::Model* cm = ctx.models->cmodel(*ctx.store, m.actor)) {
                            ch.rig = std::make_shared<render::ActorInstance>();
                            ch.rig->model = cm;
                            ch.rig->seed = m.unit + 7;
                            ch.rig->has_oneshot = false;
                            ch.rig->host_owned = true;
                            ch.addition = true;
                            ch.own_scale = true;
                            ch.site = kSiteOld && !args.empty() ? args[0] : site;
                            if (!hosted_birth_old()) ch.rig->send("AnimBracketStart", {"BSD", "Birth", "Stand", "Death"});
                        }
            ++messages_applied;
            continue;
        }
        bool reached = false;
        for (std::size_t ci = 0; ci < a.children.size();) {
            render::ActorChild& ch = a.children[ci];
            if (ch.name != m.actor) {
                ++ci;
                continue;
            }
            reached = true;
            if (verb == "SetScale" || verb == "SetOpacity" ||
                verb == "SetVisibility") attach_keys.insert({m.unit, ch.name});
            const bool stop = verb == "AnimBracketStop" && !args.empty() && args[0] == "BSD";
            if (stop && ch.own_scale && ch.rig && !hosted_birth_old()) {
                ch.rig->send(verb, args);
                ch.ending = true;
                ++ci;
                continue;
            }
            if (verb == "Destroy" || stop) {
                a.children.erase(a.children.begin() + long(ci));
                continue;
            }
            if (ch.rig)
                ch.rig->send(verb, args);
            else
                ch.pending.emplace_back(verb, args);
            ++ci;
        }
        if (reached) ++messages_applied;
    }
    pending = std::move(keep);
}

namespace {

std::vector<std::string> script_message_words(const std::string& message, bool strip_braces) {
    std::vector<std::string> out;
    std::size_t at = 0;
    while (at < message.size()) {
        const std::size_t e = message.find(' ', at);
        std::string w = message.substr(at, e == std::string::npos ? std::string::npos : e - at);
        if (strip_braces) {
            std::string t;
            for (char c : w)
                if (c != '{' && c != '}') t.push_back(c);
            w = std::move(t);
        }
        if (!w.empty()) out.push_back(std::move(w));
        if (e == std::string::npos) break;
        at = e + 1;
    }
    return out;
}

}

std::uint64_t ScriptActors::point_create(const MatchContext& ctx, MatchScene& scene, const std::string& model) {
    if (model.empty()) return 0;
    ScriptPoint p;
    p.model = model;
    points.push_back(std::move(p));
    keep(ctx, {Said::To::NewPoint, 0, model, {}, {}});
    flush_points(ctx, scene);
    return std::uint64_t(points.size());
}

bool ScriptActors::point_send(const MatchContext& ctx, MatchScene& scene, std::uint64_t id, const std::string& message) {
    if (id == 0 || id > points.size()) return false;
    keep(ctx, {Said::To::Point, id, {}, message, {}});
    ScriptPoint& p = points[std::size_t(id - 1)];
    if (p.host == 0) {
        p.pending.push_back(message);
        return true;
    }
    const bool ok = message == "Destroy"
        ? scene.fx_host.script_model_destroy(p.host) : scene.fx_host.script_model_send(p.host, message);
    if (ok) ++point_applied;
    return ok;
}

void ScriptActors::flush_points(const MatchContext& ctx, MatchScene& scene) {
    if (!scene.fx_host.bound()) return;
    for (ScriptPoint& p : points) {
        if (p.host != 0 || p.model.empty()) continue;
        p.host = scene.fx_host.script_model_create(p.model);
        if (p.host == 0) {
            p.model.clear();
            p.pending.clear();
            continue;
        }
        const std::vector<std::string> queued = std::move(p.pending);
        p.pending.clear();
        for (const std::string& m : queued) {
            const bool ok = m == "Destroy"
                ? scene.fx_host.script_model_destroy(p.host) : scene.fx_host.script_model_send(p.host, m);
            if (ok) ++point_applied;
        }
    }
    if (!doodad_pending.empty() && scene.doodads && ctx.models && ctx.store) {
        std::vector<std::pair<std::vector<int>, std::string>> queued = std::move(doodad_pending);
        doodad_pending.clear();
        for (const auto& q : queued) apply_doodad_message(ctx, scene, q.first, q.second);
    }
}

std::size_t ScriptActors::doodad_message(const MatchContext& ctx, MatchScene& scene, const std::vector<int>& ids,
                                         const std::string& message) {
    if (ids.empty()) return 0;
    keep(ctx, {Said::To::Doodads, 0, {}, message, ids});
    if (!scene.fx_host.bound() || !scene.doodads || !ctx.models || !ctx.store) {
        doodad_pending.emplace_back(ids, message);
        return ids.size();
    }
    return apply_doodad_message(ctx, scene, ids, message);
}

std::size_t ScriptActors::apply_doodad_message(const MatchContext& ctx, MatchScene& scene,
                                               const std::vector<int>& ids, const std::string& message) {
    if (doodad_index.empty())
        for (std::size_t i = 0; i < scene.doodads->size(); ++i) doodad_index.emplace((*scene.doodads)[i].id, i);
    const std::vector<std::string> words = script_message_words(message, true);
    if (words.empty()) return 0;
    const std::string verb = words[0];
    const std::vector<std::string> args(words.begin() + 1, words.end());
    std::size_t applied = 0;
    std::unordered_map<std::string, bool> has_rules;
    for (int id : ids) {
        const auto ix = doodad_index.find(id);
        if (ix == doodad_index.end()) continue;
        const formats::PlacedDoodad& d = (*scene.doodads)[ix->second];
        if (verb == "Signal" && doodads.find(id) == doodads.end()) {
            auto hr = has_rules.find(d.type);
            if (hr == has_rules.end()) hr = has_rules.emplace(d.type, !scene.fx_host.actor_rules(d.type,
                "CActorDoodad").empty()).first;
            if (!hr->second) continue;
        }
        ScriptDoodad& sd = doodads[id];
        if (!sd.base) {
            sd.base = ctx.models->doodad_model(*ctx.store, d.type, d.variation);
            if (!sd.base) {
                doodads.erase(id);
                continue;
            }
            sd.inst.model = sd.base;
            sd.inst.host_owned = true;
            sd.inst.seed = doodad_seed(d);
            sd.inst.bind_event_rules(scene.fx_host.actor_rules(d.type, "CActorDoodad"));
            sd.inst.raise("ActorCreation");
            sd.inst.pump(0.0f);
        }
        const std::size_t before = sd.inst.unhandled_verbs;
        sd.inst.send(verb, args);
        sd.inst.pump(0.0f);
        sd.inst.told(verb);
        if (!sd.inst.bus_model_swap.empty() && sd.inst.bus_model_swap != sd.swapped_name) {
            sd.swapped_name = sd.inst.bus_model_swap;
            sd.swapped = ctx.models->cmodel(*ctx.store, sd.swapped_name);
            if (sd.swapped) sd.inst.model = sd.swapped;
        }
        if (sd.inst.unhandled_verbs == before) {
            ++applied;
            ++doodad_applied;
        }
    }
    return applied;
}

void ScriptActors::advance_doodads(float fx_dt_ms) {
    for (auto sdk = doodads.begin(); sdk != doodads.end();) {
        ScriptActors::ScriptDoodad& sd = sdk->second;
        sd.inst.advance(sd.inst.first_step(fx_dt_ms));
        sd.inst.raise_model_events();
        sd.inst.pump(fx_dt_ms);
        if (!sd.inst.top_slot() && !sd.inst.bus_visible_set && !sd.inst.bus_opacity_set && sd.swapped_name.empty() &&
            sd.inst.queued.empty())
            sdk = doodads.erase(sdk);
        else
            ++sdk;
    }
}

}
