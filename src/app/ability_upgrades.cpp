#include "omc/app/ability_upgrades.hpp"

#include <algorithm>
#include <cstdio>
#include <set>
#include <utility>
#include <vector>

#include "omc/core/env_once.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/upgrades.hpp"
#include "omc/rules/script_writes.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

namespace {

using Place = std::pair<std::string, std::string>;

std::string path_of(const data::UpgradeEffect& e) {
    const std::size_t one = e.reference.find(','), two = one == std::string::npos ? one : e.reference.find(',', one + 1);
    return two == std::string::npos ? std::string() : e.reference.substr(two + 1);
}

bool folded_elsewhere(const data::Catalog& base, const data::UpgradeEffect& e, const std::string& path, bool flat) {
    if (e.catalog == "Abil" ? path == "Range[0]" : flat) return false;
    return script_write_acts(base, e.catalog, e.entry, path);
}

void collect(const data::Catalog& cat, const std::string& family, const std::string& id, std::set<Place>& out);

void collect_links(const data::Catalog& cat, const core::XmlNode& node, std::set<Place>& out) {
    for (const auto& a : node.attrs) {
        if (a.second.empty()) continue;
        for (const char* family : {"CEffect", "CBehavior", "CValidator"})
            if (cat.find(family, a.second)) collect(cat, family, a.second, out);
    }
    for (const core::XmlNode& c : node.children) collect_links(cat, c, out);
}

void collect(const data::Catalog& cat, const std::string& family, const std::string& id, std::set<Place>& out) {
    if (!out.emplace(family, id).second) return;
    const std::vector<core::XmlNode> nodes(cat.resolved(family, id).begin(), cat.resolved(family, id).end());
    for (const core::XmlNode& n : nodes) collect_links(cat, n, out);
}

std::string number_text(double v) {
    char text[48];
    std::snprintf(text, sizeof text, "%.6f", v);
    return text;
}

}

AbilityUpgrades::Written AbilityUpgrades::write(const data::Catalog& base, const sim::World& world, std::int32_t player,
                                                const std::string& ability, bool flat) const {
    std::vector<const data::UpgradeEffect*> waiting;
    std::vector<std::vector<data::UpgradeEffect>> kept;
    for (const std::string& id : world.researched(player)) {
        if (!upgrades_->contains(id)) continue;
        kept.push_back(upgrades_->resolve(id));
    }
    for (const auto& all : kept)
        for (const data::UpgradeEffect& e : all)
            if (const std::string path = path_of(e); !path.empty() && !folded_elsewhere(base, e, path, flat)) waiting.push_back(&e);
    Written out;
    std::unique_ptr<data::Catalog> layer;
    for (bool more = !waiting.empty(); more;) {
        more = false;
        std::set<Place> reach;
        collect(layer ? *layer : base, "CAbil", ability, reach);
        for (const data::UpgradeEffect*& e : waiting) {
            if (!e || !reach.count({"C" + e->catalog, e->entry})) continue;
            if (!layer) layer = data::Catalog::layer_over(base);
            const std::string family = "C" + e->catalog, path = path_of(*e);
            std::string value = e->value;
            if (e->op != data::UpgradeEffect::Op::Set) {
                const std::string was = layer->value_at(family, e->entry, path);
                value = number_text(e->apply(std::strtod(was.c_str(), nullptr)));
            }
            layer->write_over(family, e->entry, path, value);
            out.writes += e->reference + "=" + value + "\x1f";
            e = nullptr;
            more = true;
        }
    }
    out.catalog = std::move(layer);
    return out;
}

const AbilityUpgrades::Written* AbilityUpgrades::written(const data::Catalog& base, const sim::World& world, std::int32_t player,
                                                         const std::string& ability, bool flat) const {
    if (!upgrades_ || player < 0 || ability.empty() || OMC_ENV_ONCE("OMC_ABILITY_UPGRADE_OLD") != nullptr) return nullptr;
    const std::vector<std::string>& list = world.researched(player);
    if (list.empty()) return nullptr;
    const std::uint32_t level = sim::RuleAccess::upgrade_level(world, player);
    Held& h = held_[std::to_string(player) + (flat ? '\x1e' : '\x1f') + ability];
    if (h.level != level || h.size != list.size() || h.last != list.back()) {
        h.now = write(base, world, player, ability, flat);
        h.level = level;
        h.size = list.size();
        h.last = list.back();
    }
    return h.now.catalog ? &h.now : nullptr;
}

}
