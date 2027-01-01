#include "omc/campaign/actor_births.hpp"

#include <memory>
#include <unordered_map>

#include "omc/campaign/mission_natives_state.hpp"
#include "omc/campaign/sound_curve.hpp"
#include "omc/data/actor_model.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/site_ops.hpp"

namespace omc::campaign {

namespace {

constexpr int kDeepest = 4;

std::string family_of(const data::Catalog& cat, const std::string& actor) {
    for (const char* family : {"CActorSound", "CActorModel", "CActorModelMaterial", "CActorSimple", "CActorBeamSimple", "CActorQuad", "CActorRegion", "CActorQuery"})
        if (cat.find(family, actor)) return family;
    return {};
}

std::array<double, 2> offset_of(const data::Catalog& cat, const std::string& family, const std::string& actor) {
    std::array<double, 2> sum{};
    for (const data::SiteOp& op : data::read_site_ops(cat, family, actor).list)
        if (op.kind == data::SiteOpKind::Offset)
            for (std::size_t k = 0; k < 2; ++k) sum[k] += double(op.v[k]);
    return sum;
}

struct Walk {
    const data::Catalog& cat;
    ActorBirths& out;
    std::string last;

    void make(const std::string& actor, const std::string& parent, std::array<double, 2> at, int depth) {
        const std::string family = family_of(cat, actor);
        if (family.empty() || depth >= kDeepest) return void(out.unread.push_back("Create " + actor));
        const std::array<double, 2> own = offset_of(cat, family, actor);
        for (std::size_t k = 0; k < 2; ++k) at[k] += own[k];
        out.steps.push_back({BirthStep::Kind::Make, actor, family, {}, at});
        last = actor;
        rows(actor, family, parent, at, depth);
    }

    void refer(const std::string& self, const std::string& parent, const data::Catalog::ActorRule& r) {
        const std::string name = r.args.empty() ? std::string() : scope_actor(r.args[0]) ? r.args[0] : global_actor(r.args[0]);
        if (name.empty()) return;
        if (r.verb == "RefClear") return out.steps.push_back({BirthStep::Kind::Forget, {}, {}, name, {}});
        const std::string what = r.args.size() > 1 ? r.args[1] : std::string();
        std::string actor;
        if (what == "::Self") actor = self;
        else if (what == "::Host" && !self.empty()) actor = parent;
        else if (what == "::LastCreated" && !last.empty()) actor = last;
        else if (!what.empty() && what.compare(0, 2, "::") != 0) actor = what;
        else if (what != "::Main") return void(out.unread.push_back(r.verb + " " + r.args[0] + " " + what));
        out.steps.push_back({BirthStep::Kind::Refer, actor, {}, name, {}});
    }

    void rows(const std::string& self, const std::string& family, const std::string& parent, const std::array<double, 2>& at, int depth) {
        for (const data::Catalog::ActorRule& r : cat.actor_rules(self.empty() ? main : self, family)) {
            if (r.head == "ActorCreation" && !r.target.empty() && r.filters.empty()) tell_named(r);
            if (r.head != "ActorCreation" || !r.target.empty()) continue;
            const bool refers = r.verb == "RefSet" || r.verb == "RefClear", makes = r.verb == "Create" && r.args.size() == 1;
            if (!r.filters.empty()) {
                if (refers || makes) out.unread.push_back(r.verb + " " + r.args[0] + " under a condition");
                continue;
            }
            if (refers) refer(self, parent, r);
            else if (makes) make(r.args[0], self, at, depth + 1);
            else if (family == "CActorSound" && !r.verb.empty())
                out.steps.push_back({BirthStep::Kind::Tell, self, family, message_of(r, noise_curve_old() ? 1 : r.args.size()), {}});
        }
    }

    static std::string message_of(const data::Catalog::ActorRule& r, std::size_t words) {
        std::string out = r.verb;
        for (std::size_t k = 0; k < words && k < r.args.size(); ++k) out += " " + r.args[k];
        return out;
    }

    void tell_named(const data::Catalog::ActorRule& r) {
        static const std::string family = "CActorSound";
        if (r.verb.empty() || r.verb == "Create" || r.target[0] == ':' || r.target[0] == '_' || noise_target_old() || !cat.find(family, r.target)) return;
        out.steps.push_back({BirthStep::Kind::Tell, r.target, family, message_of(r, r.args.size()), {}});
    }

    std::string main;
};

struct Held {
    data::DataCache<ActorBirths> units, doodads, actors;
};

Held& held() {
    static thread_local Held one;
    return one;
}

}

std::string global_actor(const std::string& name) {
    const std::size_t scope = sizeof(kGlobalScope) - 1;
    return name.compare(0, scope, kGlobalScope) == 0 ? name.substr(scope) : std::string();
}

bool scope_actor(const std::string& name) { return name.size() > 8 && name.compare(0, 8, "::scope.") == 0; }

bool noise_target_old() { return native_switch("OMC_NOISE_TARGET_OLD"); }

bool global_refs_old() { return native_switch("OMC_GLOBAL_REFS_OLD"); }

const ActorRef* ActorRefs::find(const std::string& actor_name) const {
    const auto it = names.find(global_actor(actor_name));
    return it == names.end() || !it->second.set() ? nullptr : &it->second;
}

void ActorRefs::save(script::StateWriter& w) const {
    w.count(units);
    w.flag(made);
    w.count(names.size());
    for (const auto& [name, ref] : names) {
        w.text(name);
        w.i64(ref.host);
        w.text(ref.actor);
        w.u64(ref.point);
    }
    if (places.empty()) return;
    w.count(places.size());
    for (const auto& [host, at] : places) {
        w.i64(host);
        for (const double v : at) w.bits(v);
    }
}

void ActorRefs::restore(script::StateReader& r) {
    begun = true;
    units = std::size_t(r.i32());
    made = r.flag();
    const std::size_t n = r.count(1);
    for (std::size_t k = 0; k < n && r.ok(); ++k) {
        ActorRef& ref = names[r.text()];
        ref.host = r.i64();
        ref.actor = r.text();
        ref.point = r.u64();
    }
    if (!r.ok() || r.at_end()) return;
    const std::size_t stands = r.count(1);
    for (std::size_t k = 0; k < stands && r.ok(); ++k) {
        std::array<double, 3>& at = places[r.i64()];
        for (double& v : at) v = r.bits();
    }
}

const ActorBirths& unit_births(const data::Catalog& cat, const std::string& unit_type) {
    auto& all = held().units.of(cat);
    const auto it = all.find(unit_type);
    if (it != all.end()) return it->second;
    ActorBirths out;
    Walk walk{cat, out, {}, data::unit_actor_id(cat, unit_type)};
    if (cat.find("CActorUnit", walk.main)) walk.rows({}, "CActorUnit", {}, {}, 0);
    for (const data::Catalog::ActorSubscription& s : cat.actors_on("UnitBirth", unit_type, ""))
        if (s.family != "CActorUnit" && !s.actor.empty() && s.filters.empty()) walk.make(s.actor, {}, {}, 0);
    return all.emplace(unit_type, std::move(out)).first->second;
}

const ActorBirths& doodad_births(const data::Catalog& cat, const std::string& doodad_type) {
    auto& all = held().doodads.of(cat);
    const auto it = all.find(doodad_type);
    if (it != all.end()) return it->second;
    ActorBirths out;
    Walk walk{cat, out, {}, {}};
    for (const char* family : {"CActorSound", "CActorDoodad"}) {
        if (!cat.find(family, doodad_type)) continue;
        out.steps.push_back({BirthStep::Kind::Make, doodad_type, family, {}, {}});
        walk.rows(doodad_type, family, {}, {}, 0);
        break;
    }
    return all.emplace(doodad_type, std::move(out)).first->second;
}

const ActorBirths& actor_births(const data::Catalog& cat, const std::string& actor) {
    auto& all = held().actors.of(cat);
    const auto it = all.find(actor);
    if (it != all.end()) return it->second;
    ActorBirths out;
    Walk walk{cat, out, {}, {}};
    if (!family_of(cat, actor).empty()) walk.make(actor, {}, {}, 0);
    return all.emplace(actor, std::move(out)).first->second;
}

bool scoped_child(const data::Catalog& cat, const std::string& unit_type, const std::string& name, std::string& actor) {
    bool set = false;
    for (const BirthStep& s : unit_births(cat, unit_type).steps) {
        if (s.text != name || (s.kind != BirthStep::Kind::Refer && s.kind != BirthStep::Kind::Forget)) continue;
        set = s.kind == BirthStep::Kind::Refer;
        actor = s.actor;
    }
    return set;
}

}
