#pragma once

#include <functional>
#include <optional>
#include <string>

#include "omc/data/catalog.hpp"

namespace omc::data {

template <class T, class Extract>
std::optional<T> Catalog::walk_effect_first(
    const std::string& effect_id, int depth, Extract&& extract,
    const std::function<std::optional<T>(const std::string&, int)>& trailing) const {
    if (depth > 32) return std::nullopt;
    const Entry* e = find("CEffect", effect_id);
    if (!e) return std::nullopt;
    bool terminal = false;
    if (std::optional<T> here = extract(effect_id, e->tag, depth, terminal); terminal) return here;
    for (const char* f : {"ImpactEffect", "InitialEffect", "FinalEffect", "ExpireEffect"})
        if (auto link = scalar("CEffect", effect_id, f); link && !link->empty())
            if (auto d = walk_effect_first<T>(*link, depth + 1, extract, trailing)) return d;
    for (const char* f : {"EffectArray", "PeriodicEffectArray", "CaseArray"})
        for (const std::string& link : array_links("CEffect", effect_id, f))
            if (!link.empty())
                if (auto d = walk_effect_first<T>(link, depth + 1, extract, trailing)) return d;
    if (trailing)
        if (auto d = trailing(effect_id, depth)) return d;
    return std::nullopt;
}

template <class T>
std::optional<T> Catalog::walk_damage_tree(
    const std::string& effect_id, int depth,
    const std::function<std::optional<T>(const std::string&)>& at_damage,
    const std::function<T(T, const std::string&)>& periodic) const {
    if (depth > 32) return std::nullopt;
    const Entry* e = find("CEffect", effect_id);
    if (!e) return std::nullopt;
    const std::string& tag = e->tag;
    if (tag == "CEffectDamage") return at_damage(effect_id);
    auto follow = [&](const char* f) -> std::optional<T> {
        if (auto link = scalar("CEffect", effect_id, f); link && !link->empty())
            return walk_damage_tree<T>(*link, depth + 1, at_damage, periodic);
        return std::nullopt;
    };
    auto follow_array = [&](const char* f) -> std::optional<T> {
        for (const std::string& link : array_links("CEffect", effect_id, f))
            if (!link.empty())
                if (auto d = walk_damage_tree<T>(link, depth + 1, at_damage, periodic))
                    return d;
        return std::nullopt;
    };
    if (tag == "CEffectLaunchMissile") {
        if (auto d = follow("ImpactEffect")) return d;
    } else if (tag == "CEffectCreatePersistent") {
        if (auto d = follow_array("PeriodicEffectArray")) return periodic(*d, effect_id);
        if (auto d = follow("InitialEffect")) return d;
    } else if (tag == "CEffectSet") {
        if (auto d = follow_array("EffectArray")) return d;
    } else if (tag == "CEffectSwitch") {
        for (const std::string& ce : switch_effects(effect_id))
            if (auto d = walk_damage_tree<T>(ce, depth + 1, at_damage, periodic))
                return d;
    }
    for (const char* f : {"ImpactEffect", "InitialEffect", "FinalEffect", "ExpireEffect"})
        if (auto d = follow(f)) return d;
    for (const char* f : {"EffectArray", "PeriodicEffectArray", "CaseArray"})
        if (auto d = follow_array(f)) return d;
    return std::nullopt;
}

}
