#include "omc/rules/player_catalog.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "omc/core/env_once.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/upgrades.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

namespace {

bool starts(const std::string& s, const std::string& with) { return s.rfind(with, 0) == 0; }

bool ends(const std::string& s, const std::string& with) {
    return s.size() >= with.size() && s.compare(s.size() - with.size(), with.size(), with) == 0;
}

std::shared_ptr<const data::Catalog> not_owned(const data::Catalog* cat) { return {std::shared_ptr<const data::Catalog>(), cat}; }

bool view_upgrades_old() { return OMC_ENV_ONCE("OMC_CATALOG_VIEW_UPGRADES_OLD") != nullptr; }

bool price_path(const std::string& path) { return ends(path, "[Minerals]") || ends(path, "[Vespene]"); }

bool ability_path(const std::string& tag, const std::string& path) {
    const bool row = starts(path, "InfoArray["), button = ends(path, ".Requirements") || ends(path, ".DefaultButtonFace");
    if (starts(path, "CmdButtonArray[")) return button;
    if (starts(path, "Cost[0].Resource[") || starts(path, "Cost.Resource[")) return tag == "CAbilMorph" && price_path(path);
    if (!row) return false;
    if (path.find("].Button.") != std::string::npos) return button;
    if (path.find("].Resource[") != std::string::npos) return price_path(path);
    if (ends(path, "].Time")) return tag == "CAbilBuild" || tag == "CAbilResearch" || tag == "CAbilWarpTrain";
    return tag == "CAbilWarpTrain" && ends(path, "].Charge.TimeUse");
}

struct Reference {
    std::string catalog, entry, path;
    explicit Reference(const std::string& whole) {
        const std::size_t one = whole.find(','), two = one == std::string::npos ? one : whole.find(',', one + 1);
        if (two == std::string::npos) return;
        catalog = whole.substr(0, one);
        entry = whole.substr(one + 1, two - one - 1);
        path = whole.substr(two + 1);
    }
};

bool product_path(const Reference& r) {
    return r.catalog == "Abil" && starts(r.path, "InfoArray[") && r.path.find("].Unit[") != std::string::npos;
}

class ViewWriter {
public:
    explicit ViewWriter(data::Catalog& to) : to_(to) {}
    void write(const data::UpgradeEffect& e) {
        const Reference r(e.reference);
        const std::string family = "C" + r.catalog;
        if (e.op == data::UpgradeEffect::Op::Set) {
            now_.erase(e.reference);
            to_.write_over(family, r.entry, r.path, e.value);
            return;
        }
        auto at = now_.find(e.reference);
        if (at == now_.end()) {
            const std::string was = to_.value_at(family, r.entry, r.path);
            if (was.empty()) return;
            at = now_.emplace(e.reference, std::strtod(was.c_str(), nullptr)).first;
        }
        at->second = e.apply(at->second);
        char text[48];
        std::snprintf(text, sizeof text, "%.9g", at->second);
        to_.write_over(family, r.entry, r.path, text);
    }

private:
    data::Catalog& to_;
    std::map<std::string, double> now_;
};

}

bool catalog_view_old() { return OMC_ENV_ONCE("OMC_CATALOG_VIEW_OLD") != nullptr; }

bool catalog_view_acts(const data::Catalog& cat, const std::string& catalog, const std::string& entry, const std::string& path) {
    if (catalog_view_old()) return false;
    if (catalog == "Unit") return path == "Food" || (starts(path, "CostResource[") && price_path(path));
    if (catalog == "Button") return path == "Icon" || path == "Tooltip" || path == "Name" || path == "Hotkey";
    if (catalog == "Requirement") return starts(path, "NodeArray[");
    const data::Catalog::Entry* e = catalog == "Abil" ? cat.find("CAbil", entry) : nullptr;
    return e && ability_path(e->tag, path);
}

struct PlayerCatalogs::View {
    const data::Catalog* base = nullptr;
    const data::UpgradeCatalog* upgrades = nullptr;
    std::uint64_t stamp = 0;
    std::uint32_t level = 0;
    std::size_t size = 0;
    std::string last;
    std::vector<std::string> writes;
    std::shared_ptr<data::Catalog> catalog;
};

PlayerCatalogs::PlayerCatalogs() = default;
PlayerCatalogs::~PlayerCatalogs() = default;
PlayerCatalogs::PlayerCatalogs(const PlayerCatalogs& o) : upgrades_(o.upgrades_) {}
PlayerCatalogs& PlayerCatalogs::operator=(const PlayerCatalogs& o) {
    if (o.upgrades_) upgrades_ = o.upgrades_;
    return *this;
}

std::shared_ptr<const data::Catalog> PlayerCatalogs::of(const data::Catalog* cat, const sim::World& world, std::int32_t player) {
    if (!cat) return nullptr;
    const data::Catalog* base = cat->layered_on() ? cat->layered_on() : cat;
    const std::vector<std::string>& list = world.researched(player);
    if (player < 0 || list.empty() || catalog_view_old()) return not_owned(base);
    std::unique_ptr<View>& slot = views_[player];
    if (!slot) slot = std::make_unique<View>();
    View& v = *slot;
    const std::uint32_t level = sim::RuleAccess::upgrade_level(world, player);
    const data::UpgradeCatalog* up = view_upgrades_old() ? nullptr : upgrades_;
    const bool kept = v.base == base && v.upgrades == up && v.stamp == base->data_stamp();
    if (kept && v.level == level && v.size == list.size() && v.last == list.back()) return v.catalog ? v.catalog : not_owned(base);
    v.level = level;
    v.size = list.size();
    v.last = list.back();
    static const data::UpgradeCatalog none;
    const data::UpgradeCatalog& book = up ? *up : none;
    const auto acts = [&](const std::string& id, const data::UpgradeEffect& e) {
        const Reference r(e.reference);
        return catalog_view_acts(*base, r.catalog, r.entry, r.path) || (!data::is_script_write(id) && product_path(r));
    };
    std::vector<std::string> writes;
    for (const std::string& id : list) {
        if (!data::is_script_write(id) && !book.contains(id)) continue;
        const std::vector<data::UpgradeEffect>& all = book.resolve(id);
        if (std::any_of(all.begin(), all.end(), [&](const data::UpgradeEffect& e) { return acts(id, e); })) writes.push_back(id);
    }
    if (kept && writes == v.writes) return v.catalog ? v.catalog : not_owned(base);
    v.base = base;
    v.upgrades = up;
    v.stamp = base->data_stamp();
    v.writes = std::move(writes);
    v.catalog.reset();
    if (v.writes.empty()) return not_owned(base);
    v.catalog = data::Catalog::layer_over(*base);
    ViewWriter writer(*v.catalog);
    for (const std::string& id : v.writes)
        for (const data::UpgradeEffect& e : book.resolve(id))
            if (acts(id, e)) writer.write(e);
    return v.catalog;
}

}
