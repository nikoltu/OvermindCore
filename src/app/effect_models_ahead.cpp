#include "omc/app/effect_models_ahead.hpp"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <utility>

#include "omc/app/melee_models.hpp"
#include "omc/app/unit_pictures.hpp"
#include "omc/data/actor_catalog.hpp"
#include "omc/data/actor_model.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

bool EffectModelsAhead::old() {
    static const bool off = std::getenv("OMC_EFFECT_MODELS_AHEAD_OLD") != nullptr;
    return off;
}

namespace {

using Kind = ModelUse;
using Rows = std::map<std::string, std::vector<std::pair<std::string, std::string>>>;

class Planner {
public:
    Planner(const data::Catalog& cat, const data::ActorCatalog* actors, std::deque<EffectModelsAhead::Want>& out) : cat_(cat), actors_(actors), out_(out) {
        for (const auto& [mark, actors] : cat.actors_by_mark())
            for (const data::ActorSubscription& s : *actors)
                if (const std::size_t cut = mark.rfind('.'); !s.actor.empty() && cut != std::string::npos) on_[mark.substr(0, cut)].emplace_back(s.family, s.actor);
    }

    void run(const std::vector<std::string>& units) {
        for (const std::string& u : units) add("CUnit", u, 0);
        while (!open_.empty()) {
            const Entry e = open_.front();
            open_.pop_front();
            visit(e);
        }
    }

private:
    struct Entry {
        std::string family, id;
        int depth = 0;
    };

    void add(const std::string& family, const std::string& id, int depth) {
        constexpr int kProduced = 1;
        if (id.empty() || !cat_.find(family, id)) return;
        if (family == "CUnit" && depth > kProduced) return;
        if (seen_.emplace(family, id).second) open_.push_back({family, id, depth});
    }

    void want(Kind kind, const std::string& id, unsigned pick = 0) {
        if (!id.empty() && (wanted_.emplace(kind, id).second || pick)) out_.push_back({kind, id, pick, {}});
    }

    void visit(const Entry& e) {
        if (e.family == "CUnit") {
            want(Kind::Unit, e.id);
            unit_actor(e.id);
            for (const core::XmlNode& n : cat_.resolved(e.family, e.id)) {
                if (n.name == "AbilArray") add("CAbil", n.attr_or("Link", ""), e.depth);
                else if (n.name == "BehaviorArray") add("CBehavior", n.attr_or("Link", ""), e.depth);
                else if (n.name == "WeaponArray") add("CWeapon", n.attr_or("Link", ""), e.depth);
            }
        } else {
            if (e.family == "CWeapon") want(Kind::Weapon, e.id);
            for (const core::XmlNode& n : cat_.resolved(e.family, e.id)) names(n, e);
        }
        if (const auto rows = on_.find(e.family.substr(1) + "." + e.id); rows != on_.end())
            for (const auto& [family, actor] : rows->second) look(family, actor);
    }

    void names(const core::XmlNode& n, const Entry& e) {
        for (const auto& [key, value] : n.attrs) {
            add("CEffect", value, e.depth);
            add("CBehavior", value, e.depth);
            add("CUpgrade", value, e.depth);
            add("CUnit", value, e.depth + 1);
        }
        for (const core::XmlNode& c : n.children) names(c, e);
    }

    void unit_actor(const std::string& unit) {
        if (const data::CActorUnit* a = actors_ ? actors_->actor_for_unit(unit) : nullptr)
            for (const auto* rows : {&a->death_array, &a->death_customs})
                for (const data::ActorDeath& d : *rows) death(d.model_link);
        rules("CActorUnit", data::unit_actor_id(cat_, unit));
    }

    void death(const std::string& link) {
        constexpr int kMostLooks = 4;
        if (link.empty() || wanted_.count({Kind::Death, link})) return;
        const std::string looks = cat_.scalar("CModel", cat_.scalar("CActorModel", link, "Model").value_or(link), "VariationCount").value_or("1");
        want(Kind::Death, link);
        for (int i = 1; i < std::min(kMostLooks, std::atoi(looks.c_str())); ++i) want(Kind::Death, link, unsigned(i));
    }

    void look(const std::string& family, const std::string& actor) {
        if (actor.empty() || !looked_.emplace(family, actor).second) return;
        if (family == "CActorUnit" || family == "CActorSound" || family == "CActorMissile") return;
        if (family.rfind("CActorBeam", 0) == 0) want(Kind::Beam, actor);
        std::string model = cat_.scalar(family, actor, "Model").value_or("");
        if (model.empty() || model.find("##") != std::string::npos) model = actor;
        if (cat_.find("CModel", model)) want(Kind::Effect, model);
        rules(family, actor);
    }

    void rules(const std::string& family, const std::string& actor) {
        for (const data::Catalog::ActorRule& r : cat_.actor_rules(actor, family)) {
            if (r.args.empty()) continue;
            if (r.verb == "ModelSwap" || r.verb == "ModelMaterialApply") {
                if (cat_.find("CModel", r.args[0])) want(Kind::Effect, r.args[0]);
            } else if (r.verb == "Create" && r.target.empty()) {
                for (const char* fam : {"CActorModel", "CActorModelMaterial", "CActorSimple", "CActorBeamSimple"})
                    if (cat_.find(fam, r.args[0])) {
                        look(fam, r.args[0]);
                        break;
                    }
            }
        }
    }

    const data::Catalog& cat_;
    const data::ActorCatalog* actors_;
    std::deque<EffectModelsAhead::Want>& out_;
    Rows on_;
    std::deque<Entry> open_;
    std::set<std::pair<std::string, std::string>> seen_, looked_;
    std::set<std::pair<Kind, std::string>> wanted_;
};

}

void EffectModelsAhead::plan(const data::Catalog& cat, const data::ActorCatalog* actors, const std::vector<std::string>& units) {
    wants_.clear();
    if (!old()) Planner(cat, actors, wants_).run(units);
}

void EffectModelsAhead::step(MeleeModels& models, casc::Storage& store) {
    using Clock = std::chrono::steady_clock;
    constexpr std::size_t kTogether = 4;
    constexpr auto kFrame = std::chrono::milliseconds(2);
    constexpr auto kPictures = std::chrono::seconds(10);
    const auto from = Clock::now();
    for (std::size_t i = 0; i < wants_.size() && i < kTogether && Clock::now() < from + kFrame;) {
        Want& want = wants_[i];
        if (want.since == Clock::time_point{}) want.since = from;
        std::vector<const formats::Model*> made;
        bool ready = want.kind == ModelUse::Unit ? models.unit_ready(store, want.id, MeleeModels::memory_limit()) : models.effect_ready(store, want.kind, want.id, want.pick, made);
        if (ready && want.kind == ModelUse::Unit) made.push_back(models.model_for(want.id));
        if (ready && unit_pictures() && from - want.since < kPictures)
            for (const formats::Model* m : made) ready = (!m || unit_pictures()(*m, store)) && ready;
        if (!ready) {
            ++i;
            continue;
        }
        wants_.erase(wants_.begin() + std::ptrdiff_t(i));
        if (models.memory_bytes(nullptr) >= MeleeModels::memory_limit()) wants_.clear();
    }
}

}
