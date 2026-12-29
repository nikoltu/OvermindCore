#include "omc/app/death_filters.hpp"

#include <cstdlib>
#include <utility>

#include "omc/data/catalog.hpp"
#include "omc/render/quality.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

namespace {

constexpr int kMaxDepth = 8;

std::string field(const data::Catalog& cat, const std::string& vid, const std::string& tag, const char* name,
                  const char* fallback) {
    if (auto v = cat.scalar("CValidator", vid, name)) return *v;
    if (auto d = cat.tag_default_scalar(tag, name); d && !d->empty()) return *d;
    return fallback;
}

bool reads_power(const data::Catalog& cat, const std::string& vid, int depth) {
    if (depth > kMaxDepth) return false;
    const data::Catalog::Entry* e = cat.find("CValidator", vid);
    if (!e) return false;
    if (e->tag == "CValidatorUnitComparePowerUserLevel") return true;
    if (e->tag == "CValidatorCombine")
        for (const std::string& c : cat.array_links("CValidator", vid, "CombineArray"))
            if (reads_power(cat, c, depth + 1)) return true;
    return false;
}

int compare_power(const std::string& cmp, int want, const sim::Unit& u) {
    if (!u.needs_power || !u.power_managed) return -1;
    const bool on = u.powered;
    if (on && want > 0 && !(want == 1 && (cmp == "LT" || cmp == "GE"))) return -1;
    const int have = on ? 1 : 0;
    if (cmp == "EQ") return have == want;
    if (cmp == "NE") return have != want;
    if (cmp == "LT") return have < want;
    if (cmp == "LE") return have <= want;
    if (cmp == "GT") return have > want;
    if (cmp == "GE") return have >= want;
    return -1;
}

int evaluate(const data::Catalog& cat, const sim::World& w, std::uint32_t unit, const std::string& vid,
             DeathValidatorCache& cache, int depth) {
    if (depth > kMaxDepth) return -1;
    if (!reads_power(cat, vid, depth)) return death_validator_passes(cat, w, unit, vid, cache);
    const std::string tag = cat.find("CValidator", vid)->tag;
    int result = -1;
    if (tag == "CValidatorCombine") {
        const bool all = field(cat, vid, tag, "Type", "Or") == "And";
        result = all ? 1 : 0;
        for (const std::string& c : cat.array_links("CValidator", vid, "CombineArray")) {
            const int k = evaluate(cat, w, unit, c, cache, depth + 1);
            if (k < 0) return -1;
            if (all && k == 0) result = 0;
            if (!all && k == 1) result = 1;
        }
    } else {
        result = compare_power(field(cat, vid, tag, "Compare", "EQ"), std::atoi(field(cat, vid, tag, "Value", "0").c_str()),
                               w.units()[unit]);
    }
    if (result >= 0 && field(cat, vid, tag, "Negate", "0") == "1") result = 1 - result;
    return result;
}

int answer(const data::Catalog& cat, const sim::World& w, std::uint32_t unit, const std::string& filter,
           const render::ActorInstance* actor, DeathValidatorCache& cache) {
    const std::size_t sp = filter.find(' ');
    const std::string key = filter.substr(0, sp);
    const std::string arg = sp == std::string::npos ? std::string() : filter.substr(sp + 1);
    if (key == "Option" || key == "ModelIsLowQuality")
        return render::quality_terms_old() ? -1 : render::quality_term(render::render_quality(), key, arg);
    if (key == "AnimPlaying") return actor && !arg.empty() ? int(actor->anim_playing(arg)) : -1;
    if (key == "ValidateUnit") return power_validator_passes(cat, w, unit, arg, cache);
    return -1;
}

}

int power_validator_passes(const data::Catalog& cat, const sim::World& w, std::uint32_t unit, const std::string& vid,
                           DeathValidatorCache& cache) {
    if (unit >= w.units().size() || !reads_power(cat, vid, 0)) return -1;
    return evaluate(cat, w, unit, vid, cache, 0);
}

std::vector<data::ActorRule> answer_death_filters(const data::Catalog& cat, const std::vector<data::ActorRule>& rules,
                                                  const sim::World& w, std::uint32_t unit,
                                                  const render::ActorInstance* actor, DeathValidatorCache& cache) {
    static const bool kOld = std::getenv("OMC_DEATH_ACTOR_FILTERS_OLD") != nullptr;
    if (kOld) return rules;
    std::vector<data::ActorRule> out;
    for (const data::ActorRule& r : rules) {
        if (r.event_head != "UnitDeathCustomize") continue;
        data::ActorRule kept = r;
        kept.filters.clear();
        bool refused = false;
        for (const std::string& f : r.filters) {
            const std::size_t from = f.find_first_not_of(" !");
            const bool negated = f.find('!') < from;
            const int v = from == std::string::npos ? -1 : answer(cat, w, unit, f.substr(from), actor, cache);
            if (v < 0) kept.filters.push_back(f);
            else if ((v == 1) == negated) refused = true;
        }
        if (!refused) out.push_back(std::move(kept));
    }
    return out;
}

}
