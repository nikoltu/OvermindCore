#include <algorithm>
#include <numeric>
#include <utility>

#include "omc/sim/rule_access.hpp"

namespace omc::sim {

void RuleAccess::set_cast_energy_fold(World& w, CastCooldownFold fold) { w.rules_.cast_energy_fold = std::move(fold); }

void RuleAccess::set_cast_variant(World& w, CastVariantOf of) { w.rules_.cast_variant = std::move(of); }

std::int32_t RuleAccess::cast_variant(World& w, const Unit& u, std::int32_t ability) {
    if (!w.rules_.cast_variant || u.player < 0 || w.researched(u.player).empty()) return ability;
    const std::int32_t own = w.rules_.cast_variant(u, ability);
    return own >= 0 && std::size_t(own) < w.abilities_.size() ? own : ability;
}

void RuleAccess::hide_variant(World& w, std::int32_t ability) {
    if (ability < 0 || std::size_t(ability) >= w.abilities_.size()) return;
    w.abilities_[std::size_t(ability)].abil_tag = 0;
    w.abilities_[std::size_t(ability)].cooldown_tag = 0;
}

Fixed RuleAccess::cast_energy(const World& w, const Unit& u, std::int32_t ability, Fixed base) {
    return w.rules_.cast_energy_fold && base.raw() > 0 && u.player >= 0 && !w.researched(u.player).empty() ? w.rules_.cast_energy_fold(u, ability, base) : base;
}

std::uint32_t RuleAccess::upgrade_level(const World& w, std::int32_t player) {
    const auto at = w.production_.researched_place.find(player);
    return at == w.production_.researched_place.end() ? std::uint32_t(w.researched(player).size()) : at->second.back() + 1;
}

std::uint32_t RuleAccess::upgrade_place(const World& w, std::int32_t player, std::size_t k) {
    const auto at = w.production_.researched_place.find(player);
    return at == w.production_.researched_place.end() ? std::uint32_t(k) : at->second[k];
}

std::size_t RuleAccess::upgrades_below(const World& w, std::int32_t player, std::uint32_t level) {
    const auto at = w.production_.researched_place.find(player);
    if (at == w.production_.researched_place.end()) return std::min(w.researched(player).size(), std::size_t(level));
    const auto end = at->second.begin() + std::ptrdiff_t(std::min(at->second.size(), w.researched(player).size()));
    return std::size_t(std::lower_bound(at->second.begin(), end, level) - at->second.begin());
}

void RuleAccess::drop_upgrade(World& w, std::int32_t player, std::size_t k) {
    std::vector<std::string>& list = w.production_.researched[player];
    if (k + 1 >= list.size()) return;
    std::vector<std::uint32_t>& place = w.production_.researched_place[player];
    if (place.empty()) {
        place.resize(list.size());
        std::iota(place.begin(), place.end(), 0u);
    }
    list.erase(list.begin() + std::ptrdiff_t(k));
    place.erase(place.begin() + std::ptrdiff_t(k));
}

void RuleAccess::set_upgrade_change(World& w, UpgradeChange change) { w.rules_.upgrade_change = std::move(change); }

void RuleAccess::add_upgrade_level(World& w, std::int32_t player, const std::string& id) {
    std::vector<std::string>& list = w.production_.researched[player];
    if (const auto at = w.production_.researched_place.find(player); at != w.production_.researched_place.end()) {
        std::vector<std::uint32_t>& place = at->second;
        if (place.size() > list.size()) ++place.back();
        else place.push_back(place.back() + 1);
    }
    list.push_back(id);
}

bool RuleAccess::take_upgrade_level(World& w, std::int32_t player, const std::string& id) {
    const auto found = w.production_.researched.find(player);
    if (found == w.production_.researched.end()) return false;
    std::vector<std::string>& list = found->second;
    const auto last = std::find(list.rbegin(), list.rend(), id);
    if (last == list.rend()) return false;
    const std::size_t k = std::size_t(list.rend() - last) - 1;
    const auto lose = [&](Unit& u) {
        if (!u.alive || u.player != player) return;
        const std::size_t folded = upgrades_below(w, player, u.upgrades_folded);
        if (folded <= k) return;
        std::vector<std::string> had(list.begin(), list.begin() + std::ptrdiff_t(folded));
        if (u.upgrades_named) {
            const auto own = std::find(u.upgrades_held.rbegin(), u.upgrades_held.rend(), id);
            if (own == u.upgrades_held.rend() ||
                std::count(u.upgrades_held.begin(), u.upgrades_held.end(), id) < std::count(list.begin(), list.begin() + std::ptrdiff_t(folded), id))
                return;
            if (!u.upgrades_owed) had = u.upgrades_held;
            u.upgrades_held.erase(std::next(own).base());
        }
        const auto gone = std::find(had.rbegin(), had.rend(), id);
        if (gone == had.rend()) return;
        std::vector<std::string> left = had;
        left.erase(left.begin() + (had.rend() - gone) - 1);
        if (w.rules_.upgrade_change) w.rules_.upgrade_change(had, left, u);
    };
    for (Unit& u : w.units_) lose(u);
    for (Pending& p : w.production_.pending) lose(p.proto);
    for (WorkerBuild& b : w.production_.worker_builds) lose(b.proto);
    for (std::uint32_t id_of = 0; id_of < w.units_.size(); ++id_of) {
        if (const auto at = w.production_.morph_founder.find(id_of); at != w.production_.morph_founder.end()) lose(at->second);
        if (const auto at = w.production_.morph_origin.find(id_of); at != w.production_.morph_origin.end()) lose(at->second);
    }
    std::vector<std::uint32_t>& place = w.production_.researched_place[player];
    if (place.empty()) {
        place.resize(list.size());
        std::iota(place.begin(), place.end(), 0u);
    }
    const std::uint32_t next = place.back() + 1;
    const bool spare = place.size() > list.size();
    place.erase(place.begin() + std::ptrdiff_t(k));
    list.erase(list.begin() + std::ptrdiff_t(k));
    if (spare) place.back() = next;
    else place.push_back(next);
    return true;
}

}
