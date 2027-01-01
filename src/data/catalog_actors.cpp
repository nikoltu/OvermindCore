#include "omc/data/catalog.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "omc/core/env_once.hpp"

namespace omc::data {

using core::XmlNode;

namespace {

bool macro_ident_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

void replace_token(std::string& s, const std::string& from, const std::string& to) {
    if (from.empty()) return;
    for (std::size_t p; (p = s.find(from)) != std::string::npos;)
        s.replace(p, from.size(), to);
}

}

std::string Catalog::expand_actor_tokens(const std::string& in, const std::string& unit_name,
                                         const std::string& self_id) const {
    if (in.find('$') == std::string::npos && in.find("##") == std::string::npos) return in;
    std::string out;
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size();) {
        if (in[i] == '$') {
            std::size_t j = i + 1;
            while (j < in.size() && macro_ident_char(in[j])) ++j;
            if (j > i + 1) {
                if (const std::string* v = const_value(in.substr(i, j - i))) {
                    out += *v;
                    i = j;
                    continue;
                }
            }
        }
        out.push_back(in[i++]);
    }
    if (!unit_name.empty()) replace_token(out, "##unitName##", unit_name);
    if (!self_id.empty()) replace_token(out, "##id##", self_id);
    return out;
}

std::string Catalog::actor_unit_name(const std::string& actor_id,
                                     const std::string& family) const {
    if (const Entry* e = find(family, actor_id))
        if (const std::string* un = e->attr("unitName"))
            if (!un->empty()) return *un;
    return actor_id;
}

static std::string on_trim(const std::string& s) {
    std::size_t a = 0, b = s.size();
    auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (a < b && space(s[a])) ++a;
    while (b > a && space(s[b - 1])) --b;
    return s.substr(a, b - a);
}

static std::vector<std::string> on_split(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == sep) {
            out.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    return out;
}

namespace {

std::string plain_row_text(const std::string& s, char sep) {
    std::string out;
    for (const std::string& part : on_split(s, sep)) {
        const std::string t = on_trim(part);
        if (t.empty()) continue;
        if (!out.empty()) out += sep;
        out += t;
    }
    return out;
}

struct RowRemoves {
    struct One {
        long at = 0;
        std::string terms, send, target;
    };
    std::vector<One> list;
    std::unordered_map<const XmlNode*, long> rows;

    template <typename Expand>
    RowRemoves(const Catalog& cat, const std::string& family, const std::string& id, const Expand& expand) {
        static const bool kOld = std::getenv("OMC_ACTOR_REMOVE_ROWS_OLD") != nullptr;
        if (kOld) return;
        std::vector<const Catalog::Entry*> chain;
        for (const Catalog::Entry* e = cat.find(family, id); e && chain.size() < 64; e = cat.find(family, e->parent)) {
            chain.push_back(e);
            if (e->parent.empty() || e->parent == e->id) break;
        }
        if (std::none_of(chain.begin(), chain.end(), [](const Catalog::Entry* e) {
                return std::any_of(e->own.begin(), e->own.end(), [](const XmlNode& n) { return n.name == "Remove"; });
            }))
            return;
        const auto text = [&](const XmlNode& n, const char* key, char sep) {
            const std::string* v = n.attr(key);
            return v ? plain_row_text(expand(*v), sep) : std::string();
        };
        long base = 0;
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            const Catalog::Entry& e = **it;
            for (std::size_t k = 0; k < e.own.size(); ++k) {
                const long at = base + (k < e.own_decl.size() ? long(e.own_decl[k]) : 0);
                if (e.own[k].name == "On") rows.emplace(&e.own[k], at);
                if (e.own[k].name != "Remove") continue;
                One r{at, text(e.own[k], "Terms", ';'), text(e.own[k], "Send", ' '), text(e.own[k], "Target", ' ')};
                if (!r.terms.empty() || !r.send.empty()) list.push_back(std::move(r));
            }
            base += long(e.decl_seen);
        }
    }

    bool hit(const XmlNode* row, const std::string& terms, const std::string& send, const std::string& target) const {
        if (list.empty()) return false;
        const auto it = rows.find(row);
        if (it == rows.end()) return false;
        const std::string t = plain_row_text(terms, ';'), s = plain_row_text(send, ' '), g = plain_row_text(target, ' ');
        for (const One& r : list)
            if (it->second < r.at && (r.terms.empty() || r.terms == t) && (r.send.empty() || r.send == s) && (r.target.empty() || r.target == g)) return true;
        return false;
    }
};

}

std::vector<Catalog::ActorRule> Catalog::actor_rules(const std::string& actor_id,
                                                     const std::string& family, bool with_macros) const {
    std::vector<ActorRule> out;
    if (actor_id.empty()) return out;
    const std::string unit_name = actor_unit_name(actor_id, family);
    std::vector<NodeSlot> on_slots = resolve_node_slots(family, actor_id, "On");
    static const bool kMacros = std::getenv("OMC_NO_ACTOR_MACROS") == nullptr;
    static const bool kEntryTokens = std::getenv("OMC_ACTOR_ENTRY_TOKENS_OLD") == nullptr;
    const auto expand = [&](const std::string& in) {
        std::string x = expand_actor_tokens(in, unit_name, actor_id);
        if (kEntryTokens && x.find("##") != std::string::npos) x = expand_entry_tokens(family, actor_id, std::move(x));
        return x;
    };
    std::vector<RowRemoves> removes;
    removes.emplace_back(*this, family, actor_id, expand);
    if (kMacros && with_macros) {
        std::vector<std::string> mids;
        for (const NodeSlot& ms : resolve_node_slots(family, actor_id, "Macros")) {
            if (ms.dead) continue;
            for (const SlotWrite& w : ms.writes)
                if (const std::string* v = w.node->attr("value"); v && !v->empty() && std::find(mids.begin(), mids.end(), *v) == mids.end()) mids.push_back(*v);
        }
        for (const std::string& mid : mids) {
            std::vector<NodeSlot> mrows = resolve_node_slots("CActorEventMacro", mid, "On");
            if (OMC_ENV_ONCE("OMC_MACRO_TRACE"))
                std::fprintf(stderr, "[macro] %s: %s -> %zu rows\n", actor_id.c_str(), mid.c_str(), mrows.size());
            for (NodeSlot& mo : mrows) on_slots.push_back(std::move(mo));
            removes.emplace_back(*this, "CActorEventMacro", mid, expand);
        }
    }
    for (const NodeSlot& slot : on_slots) {
        if (slot.dead) continue;
        const std::string* terms = nullptr;
        const std::string* send = nullptr;
        const std::string* target = nullptr;
        for (const SlotWrite& w : slot.writes) {
            if (const std::string* t = w.node->attr("Terms")) terms = t;
            if (const std::string* v = w.node->attr("Send")) send = v;
            if (const std::string* g = w.node->attr("Target")) target = g;
        }
        if (!terms && !send) continue;
        const std::string row_terms = terms ? expand(*terms) : std::string(), row_send = send ? expand(*send) : std::string();
        const std::string row_target = target ? expand(*target) : std::string();
        const XmlNode* last = slot.writes.back().node;
        if (std::any_of(removes.begin(), removes.end(), [&](const RowRemoves& rr) { return rr.hit(last, row_terms, row_send, row_target); })) {
            if (OMC_ENV_ONCE("OMC_ACTOR_REMOVE_TRACE"))
                std::fprintf(stderr, "[actorremove] %s %s: %s -> %s\n", family.c_str(), actor_id.c_str(), row_terms.c_str(), row_send.c_str());
            continue;
        }

        ActorRule r;
        r.target = row_target;
        if (terms) {
            const std::vector<std::string> clauses = on_split(row_terms, ';');
            for (std::size_t c = 0; c < clauses.size(); ++c) {
                const std::string clause = on_trim(clauses[c]);
                if (c == 0) {
                    const std::vector<std::string> f = on_split(clause, '.');
                    if (!f.empty()) r.head = f[0];
                    if (f.size() > 1) r.subject = f[1];
                    for (std::size_t i = 2; i < f.size(); ++i) {
                        if (i > 2) r.sub += '.';
                        r.sub += f[i];
                    }
                    continue;
                }
                if (clause.empty()) continue;
                const std::size_t sp = clause.find_first_of(" \t");
                if (sp == std::string::npos)
                    r.filters.emplace_back(clause, std::string{});
                else
                    r.filters.emplace_back(clause.substr(0, sp), on_trim(clause.substr(sp + 1)));
            }
        }
        if (send) {
            std::size_t i = 0;
            const std::string& v = row_send;
            while (i < v.size()) {
                while (i < v.size() && (v[i] == ' ' || v[i] == '\t')) ++i;
                const std::size_t start = i;
                while (i < v.size() && v[i] != ' ' && v[i] != '\t') ++i;
                if (i > start) {
                    std::string tok = v.substr(start, i - start);
                    if (r.verb.empty() && r.args.empty())
                        r.verb = std::move(tok);
                    else
                        r.args.push_back(std::move(tok));
                }
            }
        }
        out.push_back(std::move(r));
    }
    return out;
}

const std::vector<Catalog::ActorSubscription>& Catalog::actors_on(const std::string& head, const std::string& subject,
                                                                  const std::string& sub) const {
    static const std::vector<ActorSubscription> kNone;
    if (!actors_on_built_) {
        actors_on_built_ = true;
        std::vector<std::string> fams;
        for (const auto& [name, idmap] : ground().families_)
            if (name.rfind("CActor", 0) == 0) fams.push_back(name);
        std::sort(fams.begin(), fams.end());
        for (const std::string& fam : fams)
            for (const std::string& id : ids(fam)) {
                const Entry* e = find(fam, id);
                if (!e || e->is_default) continue;
                bool cand = false;
                for (const XmlNode& n : resolved(fam, id)) {
                    if (n.name == "Macros") cand = true;
                    if (n.name == "On")
                        if (const std::string* s = n.attr("Send"); s && on_trim(*s) == "Create") cand = true;
                    if (cand) break;
                }
                if (!cand) continue;
                for (const ActorRule& r : actor_rules(id, fam)) {
                    if (r.verb != "Create" || !r.args.empty() || !r.target.empty() || r.head.empty()) continue;
                    actors_on_[r.head + "." + r.subject + "." + r.sub].push_back({id, fam, r.filters});
                }
            }
        static const bool kVisualsOld = std::getenv("OMC_ACTOR_VISUALS_OLD") != nullptr;
        if (!kVisualsOld) {
            std::set<std::string> marks;
            for (const std::string& fam : fams)
                for (const std::string& id : ids(fam)) {
                    const Entry* e = find(fam, id);
                    if (!e || e->is_default) continue;
                    bool cand = false;
                    for (const XmlNode& n : resolved(fam, id))
                        if (n.name == "On")
                            if (const std::string* t = n.attr("Terms"); t && (t->rfind("Effect.", 0) == 0 || t->rfind("Abil.", 0) == 0)) {
                                cand = true;
                                break;
                            }
                    if (!cand) continue;
                    for (const ActorRule& r : actor_rules(id, fam, false)) {
                        if (r.subject.empty() || r.subject.find('*') != std::string::npos) continue;
                        if (r.head == "Effect" && (r.sub == "Start" || r.sub == "Stop")) {
                            marks.insert(r.head + "." + r.subject + "." + r.sub);
                        } else if (r.head == "Abil" && (r.sub == "SourceChannelStart" || r.sub == "SourceChannelStop")) {
                            const std::string eff = scalar("CAbil", r.subject, "Effect").value_or("");
                            const Entry* ee = eff.empty() ? nullptr : find("CEffect", eff);
                            if (!ee || ee->tag != "CEffectCreatePersistent") continue;
                            marks.insert("Effect." + eff + ".Start");
                            marks.insert("Effect." + eff + ".Stop");
                        }
                    }
                }
            for (const std::string& key : marks) actors_on_[key].push_back({std::string(), std::string(), {}});
        }
    }
    auto it = actors_on_.find(head + "." + subject + "." + sub);
    return it == actors_on_.end() ? kNone : it->second;
}

std::vector<std::pair<std::string, const std::vector<Catalog::ActorSubscription>*>> Catalog::actors_by_mark() const {
    actors_on("", "", "");
    std::vector<std::pair<std::string, const std::vector<ActorSubscription>*>> out;
    for (const auto& [mark, actors] : actors_on_) out.emplace_back(mark, &actors);
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return out;
}

std::optional<Catalog::MorphTransition> Catalog::morph_transition(const std::string& to_unit) const {
    if (to_unit.empty()) return std::nullopt;
    ensure_actor_by_unit();
    const auto own = actor_by_unit_.find(to_unit);
    for (const ActorSubscription& s : actors_on("AbilMorph", "*", "Start")) {
        if (s.family != "CActorUnit" || (own != actor_by_unit_.end() && own->second == s.actor)) continue;
        bool to = false;
        for (const auto& f : s.filters)
            if (f.first == "MorphTo" && f.second == to_unit) to = true;
        if (!to) continue;
        const std::optional<std::string> model = scalar("CActorUnit", s.actor, "Model");
        if (!model || model->empty() || model->find("##") != std::string::npos) continue;
        MorphTransition t;
        t.actor = s.actor;
        t.model = *model;
        for (const ActorRule& r : actor_rules(s.actor)) {
            if (r.head != "AbilMorph" || r.sub != "Start" || r.verb != "AnimPlay" || r.args.size() < 2) continue;
            bool rto = false;
            for (const auto& f : r.filters)
                if (f.first == "MorphTo" && f.second == to_unit) rto = true;
            if (!rto) continue;
            t.slot = r.args[0];
            std::size_t p = 0;
            const std::string& a = r.args[1];
            while (p <= a.size()) {
                const std::size_t e = a.find(',', p);
                const std::string tok = a.substr(p, e == std::string::npos ? std::string::npos : e - p);
                if (!tok.empty()) t.props.push_back(tok);
                if (e == std::string::npos) break;
                p = e + 1;
            }
            for (std::size_t k = 2; k < r.args.size(); ++k)
                if (r.args[k].find("PlayForever") != std::string::npos) t.play_forever = true;
            break;
        }
        if (t.props.empty()) continue;
        return t;
    }
    return std::nullopt;
}

std::string Catalog::ability_point_marker(const std::string& abil_id) const {
    std::vector<std::string> todo, seen;
    for (const XmlNode& n : resolved("CAbil", abil_id))
        if (n.name == "Effect")
            if (const std::string* v = n.attr("value"); v && !v->empty()) todo.push_back(*v);
    std::function<void(const XmlNode&)> scan = [&](const XmlNode& n) {
        for (const auto& kv : n.attrs)
            if (!kv.second.empty() && kv.second.find(',') == std::string::npos && find("CEffect", kv.second)) todo.push_back(kv.second);
        for (const XmlNode& c : n.children) scan(c);
    };
    const auto at_point = [&](const std::string& actor) {
        for (const XmlNode& n : resolved("CActorModel", actor))
            if (n.name == "HostSiteOps" && n.attr_or("Ops", "").find("SOpTargetPoint") != std::string::npos) return true;
        return false;
    };
    const auto made_by_unit = [&](const std::string& effect) -> std::string {
        const std::string head = "Effect." + effect + ".Start";
        for (const std::string& unit : ids("CActorUnit")) {
            const core::XmlNodeList& rows = resolved("CActorUnit", unit);
            if (std::none_of(rows.begin(), rows.end(), [&](const XmlNode& n) { return n.name == "On" && n.attr_or("Terms", "").rfind(head, 0) == 0; })) continue;
            for (const ActorRule& r : actor_rules(unit, "CActorUnit", false))
                if (r.verb == "Create" && r.args.size() == 1 && r.head == "Effect" && r.subject == effect && r.sub == "Start" &&
                    find("CActorModel", r.args[0]) && at_point(r.args[0]))
                    return r.args[0];
        }
        return {};
    };
    std::string fallback;
    while (!todo.empty() && seen.size() < 64) {
        const std::string e = todo.back();
        todo.pop_back();
        if (std::find(seen.begin(), seen.end(), e) != seen.end() || !find("CEffect", e)) continue;
        seen.push_back(e);
        for (const ActorSubscription& sub : actors_on("Effect", e, "Start")) {
            if (sub.family != "CActorModel") continue;
            const auto model = scalar("CActorModel", sub.actor, "Model");
            if (!model || model->empty() || model->find("##") != std::string::npos) continue;
            if (at_point(sub.actor)) return sub.actor;
            if (fallback.empty()) fallback = sub.actor;
        }
        for (const XmlNode& n : resolved("CEffect", e)) scan(n);
    }
    for (const std::string& e : seen)
        if (std::string made = made_by_unit(e); !made.empty()) return made;
    return fallback;
}

std::array<float, 3> Catalog::unit_render_scale(const std::string& unit_id) const {
    const std::array<float, 3> kIdentity{1.0f, 1.0f, 1.0f};
    if (unit_id.empty()) return kIdentity;

    ensure_actor_by_unit();
    auto it = actor_by_unit_.find(unit_id);
    if (it == actor_by_unit_.end()) return kIdentity;

    std::optional<std::string> raw = scalar("CActorUnit", it->second, "Scale");
    if (!raw || raw->empty()) return kIdentity;

    std::array<float, 3> out = kIdentity;
    std::size_t comps = 0;
    const char* p = raw->c_str();
    while (*p && comps < 3) {
        char* end = nullptr;
        const double v = std::strtod(p, &end);
        if (end == p) break;
        out[comps++] = float(v);
        p = end;
        while (*p == ',' || *p == ' ') ++p;
    }
    if (comps == 0) return kIdentity;
    if (comps == 1) out[1] = out[2] = out[0];
    return out;
}

std::optional<std::pair<float, float>> Catalog::actor_host_forward(const std::string& actor_id,
                                                          const std::string& family) const {
    for (const core::XmlNode& n : resolved(family, actor_id)) {
        if (n.name != "HostSiteOps") continue;
        const std::string ops = n.attr_or("Ops", "");
        std::size_t i = 0;
        while (i < ops.size()) {
            while (i < ops.size() && ops[i] == ' ') ++i;
            std::size_t j = i;
            while (j < ops.size() && ops[j] != ' ') ++j;
            const std::string op = ops.substr(i, j - i);
            i = j;
            if (op.empty() || !find("CActorSiteOpRotationExplicit", op)) continue;
            const std::string fwd = scalar("CActorSiteOpRotationExplicit", op, "Forward").value_or("");
            float fx = 0.0f, fy = 0.0f, fz = 0.0f;
            if (fwd.empty() || std::sscanf(fwd.c_str(), "%f,%f,%f", &fx, &fy, &fz) < 2) continue;
            if (fx == 0.0f && fy == 0.0f) continue;
            return std::make_pair(fx, fy);
        }
    }
    return std::nullopt;
}

std::optional<HostAttach> Catalog::actor_host_attach(const std::string& actor_id, const std::string& family) const {
    for (const core::XmlNode& n : resolved(family, actor_id)) {
        if (n.name != "HostSiteOps") continue;
        const std::string ops = n.attr_or("Ops", "");
        HostAttach h;
        bool attached = false;
        std::size_t i = 0;
        while (i < ops.size()) {
            while (i < ops.size() && ops[i] == ' ') ++i;
            std::size_t j = i;
            while (j < ops.size() && ops[j] != ' ') ++j;
            const std::string op = ops.substr(i, j - i);
            i = j;
            if (op.empty()) continue;
            if (find("CActorSiteOpAttach", op)) {
                for (const core::XmlNode& q : resolved("CActorSiteOpAttach", op)) {
                    if (q.name != "AttachQuery") continue;
                    std::string m = q.attr_or("Methods", "");
                    const std::size_t sp = m.find(' ');
                    if (sp != std::string::npos) m.resize(sp);
                    if (m.empty() || m.rfind("AM", 0) == 0) continue;
                    h.site = m.rfind("Ref_", 0) == 0 ? m : "Ref_" + m;
                    attached = true;
                }
            } else if (find("CActorSiteOpLocalOffset", op)) {
                for (const core::XmlNode& q : resolved("CActorSiteOpLocalOffset", op))
                    if (q.name == "LocalOffset")
                        std::sscanf(q.attr_or("value", "").c_str(), "%f,%f,%f", &h.offset[0], &h.offset[1], &h.offset[2]);
            }
        }
        if (attached) return h;
    }
    return std::nullopt;
}

float Catalog::unit_facing_radians(const std::string& unit_id) const {
    constexpr double kSchemaDefaultDeg = 360.0;
    double deg = kSchemaDefaultDeg;
    if (auto s = scalar("CUnit", unit_id, "Facing"); s && !s->empty()) {
        try {
            deg = std::stod(*s);
        } catch (const std::exception&) {
            deg = kSchemaDefaultDeg;
        }
    }
    const double rad = (deg - 90.0) * 3.14159265358979323846 / 180.0;
    const double two_pi = 2.0 * 3.14159265358979323846;
    double w = std::fmod(rad, two_pi);
    if (w < 0) w += two_pi;
    return float(w);
}

std::vector<std::vector<std::string>> Catalog::actor_progress_stages(const std::string& id) const {
    std::vector<std::vector<std::string>> out;
    for (const core::XmlNode& n : resolved("CActorProgress", id)) {
        if (n.name != "StageArray") continue;
        const std::string* ap = n.attr("AnimProps");
        if (!ap || ap->empty()) continue;
        std::vector<std::string> props;
        std::size_t s = 0;
        while (s <= ap->size()) {
            std::size_t c = ap->find(',', s);
            if (c == std::string::npos) c = ap->size();
            if (c > s) props.push_back(ap->substr(s, c - s));
            s = c + 1;
        }
        if (!props.empty()) out.push_back(std::move(props));
    }
    return out;
}

std::string Catalog::progress_actor_for_build(const std::string& build_abil) const {
    if (build_abil.empty()) return {};
    const std::string want = "Abil." + build_abil + ".BuiltStart";
    std::vector<std::string> ids_ = ids("CActorProgress");
    std::sort(ids_.begin(), ids_.end());
    for (const std::string& id : ids_)
        for (const core::XmlNode& n : resolved("CActorProgress", id))
            if (n.name == "On" && n.attr_or("Terms", "") == want) return id;
    return {};
}

std::optional<BeamActor> Catalog::beam_for_effect(const std::string& effect_id) const {
    if (effect_id.empty()) return std::nullopt;
    const std::string prefix = "Effect." + effect_id + ".";
    std::vector<std::string> ids_ = ids("CActorBeamSimple");
    for (const std::string& s : ids("CActorBeamStandard")) ids_.push_back(s);
    std::sort(ids_.begin(), ids_.end());
    for (const std::string& id : ids_) {
        const char* fam = find("CActorBeamSimple", id) ? "CActorBeamSimple" : "CActorBeamStandard";
        bool creates = false;
        std::string model;
        for (const core::XmlNode& n : resolved(fam, id)) {
            if (n.name == "Model") {
                if (const std::string* v = n.attr("value")) model = *v;
                else if (const std::string* l = n.attr("Link")) model = *l;
            } else if (n.name == "On" && n.attr_or("Send", "") == "Create") {
                const std::string terms = n.attr_or("Terms", "");
                if (terms.rfind(prefix, 0) == 0) creates = true;
            }
        }
        if (creates) return BeamActor{id, model};
    }
    return std::nullopt;
}

std::optional<std::array<float, 3>> Catalog::actor_tint(const std::string& unit_id, const std::string& terms_prefix,
                                                        const std::string& terms_contains) const {
    if (unit_id.empty()) return std::nullopt;
    ensure_actor_by_unit();
    auto it = actor_by_unit_.find(unit_id);
    if (it == actor_by_unit_.end()) return std::nullopt;
    std::optional<std::array<float, 3>> out;
    const auto expand = [&](const std::string& in) { return expand_actor_tokens(in, unit_id, it->second); };
    const RowRemoves removes(*this, "CActorUnit", it->second, expand);
    for (const XmlNode& n : resolved("CActorUnit", it->second)) {
        if (n.name != "On") continue;
        const std::string terms = n.attr_or("Terms", "");
        const std::string send = n.attr_or("Send", "");
        if (removes.hit(&n, expand(terms), expand(send), expand(n.attr_or("Target", "")))) continue;
        if (terms.rfind(terms_prefix, 0) != 0 || terms.find(terms_contains) == std::string::npos) continue;
        if (send.rfind("SetTintColor ", 0) != 0) continue;
        static const bool kOld = std::getenv("OMC_TINT_HDR_OLD") != nullptr;
        if (kOld) {
            int r = 255, g = 255, b = 255;
            if (std::sscanf(send.c_str() + 13, "%d,%d,%d", &r, &g, &b) != 3) continue;
            out = std::array<float, 3>{float(r) / 255.0f, float(g) / 255.0f, float(b) / 255.0f};
            continue;
        }
        std::vector<std::string> args;
        for (std::size_t p = 13; p < send.size();) {
            while (p < send.size() && (send[p] == ' ' || send[p] == '\t')) ++p;
            const std::size_t s0 = p;
            while (p < send.size() && send[p] != ' ' && send[p] != '\t') ++p;
            if (p > s0) args.push_back(send.substr(s0, p - s0));
        }
        TintColorArgs t;
        if (!parse_tint_color(args, t)) continue;
        out = t.rgb;
    }
    return out;
}

std::optional<float> Catalog::unit_anim_blend_time(const std::string& unit_id) const {
    if (unit_id.empty()) return std::nullopt;
    ensure_actor_by_unit();
    auto it = actor_by_unit_.find(unit_id);
    if (it == actor_by_unit_.end()) return std::nullopt;
    const auto v = scalar("CActorUnit", it->second, "AnimBlendTime");
    if (v && !v->empty()) {
        const double s = std::strtod(v->c_str(), nullptr);
        if (s >= 0.0) return float(s);
        if (s != -1.0) return std::nullopt;
    }
    static const bool kModelOld = std::getenv("OMC_MODEL_BLEND_TIME_OLD") != nullptr;
    if (kModelOld) return std::nullopt;
    const auto link = scalar("CActorUnit", it->second, "Model");
    std::string model = link ? expand_actor_tokens(*link, unit_id, it->second) : std::string();
    if (model.empty()) model = it->second;
    const auto mv = scalar("CModel", model, "AnimBlendTime");
    if (!mv || mv->empty()) return std::nullopt;
    const double s = std::strtod(mv->c_str(), nullptr);
    if (s < 0.0) return std::nullopt;
    return float(s);
}

std::vector<std::string> Catalog::minimap_priority_order() const {
    std::vector<std::string> out;
    for (const core::XmlNode& n : resolved("CActorGlobalConfig", "SYSTEM_ActorConfig")) {
        if (n.name != "MinimapRenderPriorityList") continue;
        const std::string v = n.attr_or("value", "");
        if (!v.empty()) out.push_back(v);
    }
    return out;
}

std::optional<CloakTransition> Catalog::cloak_transition(const std::string& from, const std::string& to) const {
    const core::XmlNodeList& all = resolved("CActorGlobalConfig", "SYSTEM_ActorConfig");
    for (auto it = all.rbegin(); it != all.rend(); ++it) {
        const core::XmlNode& n = *it;
        if (n.name != "CloakTransitionArray" || n.attr_or("index", "") != from) continue;
        for (const core::XmlNode& s : n.children) {
            if (s.name != "StateArray" || s.attr_or("index", "") != to) continue;
            CloakTransition t;
            t.enter = s.attr_or("Enter", "");
            t.loop = s.attr_or("Loop", "");
            for (const core::XmlNode& c : s.children) {
                if (c.name == "Enter") t.enter = c.attr_or("value", t.enter);
                if (c.name == "Loop") t.loop = c.attr_or("value", t.loop);
            }
            return t;
        }
    }
    return std::nullopt;
}

std::string Catalog::actor_cloak_model() const {
    const core::XmlNodeList& all = resolved("CActorGlobalConfig", "SYSTEM_ActorConfig");
    for (auto it = all.rbegin(); it != all.rend(); ++it)
        if (it->name == "CloakModel") return it->attr_or("value", "");
    return {};
}

std::string Catalog::minimap_render_priority(const std::string& unit_id) const {
    if (unit_id.empty()) return {};
    ensure_actor_by_unit();
    auto it = actor_by_unit_.find(unit_id);
    if (it == actor_by_unit_.end()) return {};
    if (const auto v = scalar("CActorUnit", it->second, "MinimapRenderPriority"))
        if (!v->empty()) return *v;
    return {};
}

double Catalog::unit_damage_flash_ms() const {
    for (const char* entry : {"Dflt", "CoreDflt"}) {
        if (const auto v = scalar("CGameUI", entry, "UnitDamageFlashDuration"))
            if (!v->empty()) {
                const double d = std::strtod(v->c_str(), nullptr);
                if (d > 0.0) return d;
            }
    }
    return 3000.0;
}

SelectionLook Catalog::selection_look() const {
    SelectionLook s;
    auto rgb_of = [](const std::string& v, std::array<std::uint8_t, 3>& out) {
        int a = 255, r = 0, g = 0, b = 0;
        if (std::sscanf(v.c_str(), "%d,%d,%d,%d", &a, &r, &g, &b) != 4) return;
        out = {std::uint8_t(r), std::uint8_t(g), std::uint8_t(b)};
    };
    for (const char* entry : {"Dflt", "CoreDflt"}) {
        for (const core::XmlNode& n : resolved("CGameUI", entry)) {
            if (n.name == "SelectionColors") {
                const std::string idx = n.attr_or("index", ""), v = n.attr_or("value", "");
                if (v.empty()) continue;
                if (idx == "Selected") rgb_of(v, s.selected);
                else if (idx == "Subgroup") rgb_of(v, s.subgroup);
                else if (idx == "Ally") rgb_of(v, s.ally);
                else if (idx == "Enemy") rgb_of(v, s.enemy);
                continue;
            }
            if (n.name != "SelectionData") continue;
            for (const core::XmlNode& f : n.children) {
                const std::string v = f.attr_or("value", "");
                if (v.empty()) continue;
                const double d = std::strtod(v.c_str(), nullptr);
                if (f.name == "SelectionWidth") s.width = float(d);
                else if (f.name == "SelectionInnerBoundaryRatio") s.inner_boundary = float(d);
                else if (f.name == "SelectionInnerBoundaryFallOffRatio") s.inner_falloff = float(d);
                else if (f.name == "PreselectionAlpha") s.pre_alpha = float(d);
                else if (f.name == "PreselectionRotationSpeed") s.pre_rotation = float(d);
                else if (f.name == "PreselectionSegmentCount") s.pre_segments = int(d);
                else if (f.name == "PreselectionSegmentPercentSolid") s.pre_solid = float(d);
            }
        }
    }
    if (s.pre_segments < 1) s.pre_segments = 1;
    return s;
}

OverrideColor Catalog::override_color(const std::string& index) const {
    OverrideColor c;
    for (const char* entry : {"Dflt", "CoreDflt"}) {
        for (const core::XmlNode& n : resolved("CGameUI", entry)) {
            if (n.name != "OverrideColors" || n.attr_or("index", "") != index) continue;
            for (const core::XmlNode& v : n.children) {
                if (v.name != "Value") continue;
                float r = 0, g = 0, b = 0, a = 1;
                if (std::sscanf(v.attr_or("value", "").c_str(), "%f,%f,%f,%f", &r, &g, &b, &a) < 3) continue;
                const std::string k = v.attr_or("index", "");
                if (k == "Diffuse") { c.diffuse = {r, g, b}; c.set = true; }
                else if (k == "Emissive") c.emissive = {r, g, b};
                else if (k == "Selected") c.selected = {r, g, b};
            }
        }
        if (c.set) break;
    }
    return c;
}

MinimapColors Catalog::minimap_colors() const {
    MinimapColors c;
    auto rgb_of = [](const std::string& v, std::array<std::uint8_t, 3>& out) {
        int a = 255, r = 0, g = 0, b = 0;
        if (std::sscanf(v.c_str(), "%d,%d,%d,%d", &a, &r, &g, &b) != 4) return;
        out = {std::uint8_t(r), std::uint8_t(g), std::uint8_t(b)};
    };
    for (const char* entry : {"Dflt", "CoreDflt"}) {
        for (const core::XmlNode& n : resolved("CGameUI", entry)) {
            if (n.name != "MinimapData") continue;
            for (const core::XmlNode& f : n.children) {
                const std::string v = f.attr_or("value", "");
                if (v.empty()) continue;
                if (f.name == "ResourceUnitColor") rgb_of(v, c.resource);
                else if (f.name == "FrustumColor") rgb_of(v, c.frustum);
                else if (f.name == "UnitBorderColor") rgb_of(v, c.unit_border);
                else if (f.name == "BlipUnitColor") rgb_of(v, c.blip);
                else if (f.name == "BorderSize") {
                    const double d = std::strtod(v.c_str(), nullptr);
                    if (d >= 0.0 && d < 16.0) c.border_size = float(d);
                }
                else if (f.name == "MinUnitDotSize") {
                    const double d = std::strtod(v.c_str(), nullptr);
                    if (d > 0.0 && d < 64.0) c.min_dot_size = float(d);
                }
                else if (f.name == "RadarAlpha") {
                    const double d = std::strtod(v.c_str(), nullptr);
                    if (d > 0.0 && d <= 255.0) c.radar_alpha = float(d / 255.0);
                }
            }
        }
    }
    return c;
}

std::optional<MinimapLook> Catalog::unit_minimap_icon(const std::string& unit_id) const {
    if (unit_id.empty()) return std::nullopt;
    ensure_actor_by_unit();
    auto it = actor_by_unit_.find(unit_id);
    if (it == actor_by_unit_.end()) return std::nullopt;
    const auto v = scalar("CActorUnit", it->second, "MinimapIcon");
    if (!v || v->empty()) return std::nullopt;
    MinimapLook look;
    look.icon = *v;
    if (const auto s = scalar("CActorUnit", it->second, "MinimapIconScale")) {
        const double d = std::strtod(s->c_str(), nullptr);
        if (d > 0.0) look.scale = float(d);
    }
    return look;
}

std::optional<HallucinationLook> Catalog::hallucination_look() const {
    HallucinationLook look;
    bool found = false;
    static const bool kFamOld = std::getenv("OMC_HALLUC_LOOK_OLD") != nullptr;
    std::vector<std::pair<std::string, std::string>> cands;
    for (const auto& kv : ground().families_)
        if (kFamOld ? kv.first == "CActor" : kv.first.rfind("CActor", 0) == 0)
            for (const auto& ent : kv.second) cands.emplace_back(kv.first, ent.first);
    std::sort(cands.begin(), cands.end());
    for (const auto& [fam, id] : cands) {
        const Entry* e = find(fam, id);
        if (!e) continue;
        std::string beh;
        bool tinter = false;
        for (const core::XmlNode& n : e->own) {
            if (n.name != "On") continue;
            const std::string terms = n.attr_or("Terms", "");
            const std::string send = n.attr_or("Send", "");
            if (send.rfind("Signal ", 0) == 0 && send.find("TintOn") != std::string::npos &&
                terms.rfind("Behavior.", 0) == 0) {
                const std::size_t dot = terms.find('.', 9);
                if (dot != std::string::npos && terms.compare(dot, 4, ".On;") == 0) beh = terms.substr(9, dot - 9);
            }
            if (terms.rfind("Signal.", 0) == 0 && terms.find("TintOn") != std::string::npos &&
                n.attr_or("Target", "") == "_Unit") {
                int r = 255, g = 255, b = 255;
                float op = 1.0f, blend = 0.0f;
                if (send.rfind("SetTintColor ", 0) == 0 && std::sscanf(send.c_str() + 13, "%d,%d,%d", &r, &g, &b) == 3) {
                    look.tint = {float(r) / 255.0f, float(g) / 255.0f, float(b) / 255.0f};
                    if (std::sscanf(send.c_str() + 13, "%*d,%*d,%*d %f", &blend) == 1 && blend > 0.0f) look.tint_blend_s = blend;
                    tinter = true;
                } else if (send.rfind("SetOpacity ", 0) == 0 && std::sscanf(send.c_str() + 11, "%f", &op) == 1) {
                    look.opacity = op;
                    if (std::sscanf(send.c_str() + 11, "%*f %f", &blend) == 1 && blend > 0.0f) look.opacity_blend_s = blend;
                    tinter = true;
                }
            }
        }
        if (tinter && !beh.empty()) {
            look.behavior = beh;
            found = true;
            break;
        }
    }
    if (!found) return std::nullopt;
    return look;
}

void Catalog::ensure_actor_by_unit() const {
    if (actor_by_unit_built_) return;
    actor_by_unit_built_ = true;
    for (const std::string& aid : ids("CActorUnit")) {
        const Entry* e = find("CActorUnit", aid);
        if (!e) continue;
        const std::string* un = e->attr("unitName");
        const std::string& key = (un && !un->empty()) ? *un : aid;
        actor_by_unit_.emplace(key, aid);
    }
}

}
